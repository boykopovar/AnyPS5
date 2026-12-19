#include "prx/libReactNative.Modules.Vsh.WebAppLauncher/include/InventoryExports.hpp"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "ProcessParametersFixture.hpp"

namespace {

constexpr int RN_KERNEL_ERROR_EFAULT = static_cast<int>(0x8002000Eu);

void Require(bool value) {
    if (!value) std::abort();
}

void ProcessTime() {
    Require(GetProcessTime(nullptr) == RN_KERNEL_ERROR_EFAULT);
    std::uint64_t value = 0;
    Require(GetProcessTime(&value) == 0);
}

void WalShare() {
    Require(libReactNativeWebAppLauncherShareTerminate_nid_no_patch() == 0);
    Require(libReactNativeWebAppLauncherShareFeaturePermit_nid_no_patch(1, nullptr) == 0);
    Require(libReactNativeWebAppLauncherShareFeatureProhibit_nid_no_patch(1, nullptr) == 0);
    char status = static_cast<char>(0x5A);
    Require(libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(1, &status, nullptr) == 0);
    Require(status == 0);
    Require(libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(4, &status, nullptr) == 0);
    Require(status == 0);
    Require(libReactNativeWebAppLauncherShareGetCurrentStatus_nid_no_patch(9, &status, nullptr) == 0);
    Require(status == 0);
    Require(libReactNativeWebAppLauncherShareInitialize_nid_no_patch() == 0);
    Require(libReactNativeWebAppLauncherShareTerminate_nid_no_patch() == 0);
}

void AccountBasics() {
    std::uint64_t accountId = 0x5A5A5A5A5A5A5A5Au;
    Require(GetAccountIdA(&accountId) != 0);
    char online[0x11] = {};
    Require(GetOnlineId(online) != 0);
    char country[4] = {};
    Require(GetAccountCountryA(country) != 0);
    char language[0x24] = {};
    Require(GetAccountLanguage2(language) != 0);
    std::uint8_t age = 0x5A;
    Require(GetAccountAgeA(&age) != 0);
    bool member = true;
    Require(GetAccountPsPlusStatus(&member) == 0);
    Require(!member);
    Require(GetAccountPsPlusStatus(nullptr) == 0);
    char code[0x81] = {};
    int issuer = 0;
    Require(GetAuthorizationCode("x", nullptr, code, &issuer) != 0);
}

void DialogBasics() {
    Require(ErrorDialogInit() == 0);
    Require(CommerceDialogInit() == static_cast<int>(0x80B80002u));
    Require(CommerceDialogBrowsePsPlus() == 1);
    Require(ErrorDialogOpen(0) == 0);
    int out = 0x5A5A5A5A;
    Require(SystemDialogOpen(0, &out) == 0);
    Require(out == 0);
}

void SystemEvents() {
    RegisterSystemEventCallback(nullptr, nullptr);
    CheckSystemEvents();
    Require(IsDebuggingSupported() == 1);
}

void NpWebCycle() {
    Require(NpWebTerminate() == 0);
    Require(NpWebInitialize() == static_cast<int>(0x8055A282u));
    Require(NpWebTerminate() == 0);
    Require(NpWebTerminate() == 0);
    std::int64_t request = 0x5A5A5A5A5A5A5A5ALL;
    Require(NpWebCreateRequest("g", "p", "m", nullptr, 0, &request) != 0);
    std::int32_t status = -1;
    char error[64] = {};
    Require(NpWebSendRequest(0, nullptr, 0, &status, error) != 0);
    Require(status == 0);
}

void SoundEngine() {
    Require(SoundLoad(nullptr) == -1);
    Require(SoundPlay(nullptr) == -1);
    const auto root = std::filesystem::temp_directory_path() / "anyps5_wal_sound";
    std::filesystem::remove_all(root);
    Require(std::filesystem::create_directories(root));
    const auto missing = (root / "missing.wav").string();
    const auto wave = (root / "sfx.wav").string();
    const auto emptyDir = (root / "empty").string();
    const auto fileDir = (root / "files").string();
    Require(std::filesystem::create_directories(emptyDir));
    Require(std::filesystem::create_directories(fileDir));
    {
        std::ofstream junk(fileDir + "/notes.txt", std::ios::binary);
        Require(static_cast<bool>(junk));
        junk << "not a waveform";
    }
    Require(SoundPlay(missing.c_str()) == -3);
    Require(SoundLoad(missing.c_str()) < 0);
    const auto mono = (root / "mono.wav").string();
    const auto surround = (root / "surround.wav").string();
    const auto putWave = [&](const std::string& path, std::uint32_t tag, std::uint32_t channels, std::uint32_t bits,
                             const std::vector<std::int16_t>& frames) {
        std::vector<std::uint8_t> out;
        const auto o16 = [&](std::uint32_t value) {
            out.push_back(static_cast<std::uint8_t>(value));
            out.push_back(static_cast<std::uint8_t>(value >> 8));
        };
        const auto o32 = [&](std::uint32_t value) {
            o16(value & 0xFFFFu);
            o16(value >> 16);
        };
        const auto oTag = [&](const char* tag) { out.insert(out.end(), tag, tag + 4); };
        oTag("RIFF");
        o32(20 + 16 + static_cast<std::uint32_t>(frames.size() * 2u));
        oTag("WAVE");
        oTag("fmt ");
        o32(16);
        o16(tag);
        o16(channels);
        o32(48000);
        o32(48000 * channels * bits / 8u);
        o16(static_cast<std::uint32_t>(channels * bits / 8u));
        o16(bits);
        oTag("data");
        o32(static_cast<std::uint32_t>(frames.size() * 2u));
        for (const auto sample : frames) o16(static_cast<std::uint16_t>(sample));
        std::ofstream file(path, std::ios::binary);
        Require(static_cast<bool>(file));
        file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    };
    std::vector<std::uint8_t> bytes;
    const auto put16 = [&](std::uint32_t value) {
        bytes.push_back(static_cast<std::uint8_t>(value));
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    };
    const auto put32 = [&](std::uint32_t value) {
        put16(value & 0xFFFFu);
        put16(value >> 16);
    };
    const auto putTag = [&](const char* tag) { bytes.insert(bytes.end(), tag, tag + 4); };
    putTag("RIFF");
    put32(20 + 16 + 800);
    putTag("WAVE");
    putTag("fmt ");
    put32(16);
    put16(3);
    put16(2);
    put32(48000);
    put32(48000 * 8);
    put16(8);
    put16(32);
    putTag("data");
    put32(800);
    bytes.resize(bytes.size() + 800, 0);
    {
        std::ofstream file(wave, std::ios::binary);
        Require(static_cast<bool>(file));
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    Require(SoundLoad(wave.c_str()) == 0);
    Require(SoundLoad(wave.c_str()) == 0);
    Require(SoundPlay(wave.c_str()) == 0);
    Require(SoundPlay(missing.c_str()) == -3);
    std::vector<std::int16_t> monoFrames(100, 1000);
    putWave(mono, 1, 1, 16, monoFrames);
    Require(SoundLoad(mono.c_str()) == 0);
    Require(SoundPlay(mono.c_str()) == 0);
    std::vector<std::int16_t> surroundFrames(6 * 50, 2000);
    putWave(surround, 1, 6, 16, surroundFrames);
    Require(SoundLoad(surround.c_str()) == 0);
    Require(SoundPlay(surround.c_str()) == 0);
    Require(SoundLoad(emptyDir.c_str()) < 0);
    Require(SoundLoad(fileDir.c_str()) == -4);
    Require(SoundLoad(root.string().c_str()) == 0);
    SoundTerminate();
    Require(SoundPlay(wave.c_str()) == -3);
    SoundTerminate();
    std::filesystem::remove_all(root);
}

}

int main() {
    static std::array<std::byte, 64> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()));
    const std::uint32_t sdkVersion = 0x03200000;
    std::memcpy(process.data() + 16, &sdkVersion, sizeof(sdkVersion));
    ProcessTime();
    WalShare();
    AccountBasics();
    DialogBasics();
    SystemEvents();
    NpWebCycle();
    SoundEngine();
}
