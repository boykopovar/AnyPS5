#include "SceTypes.hpp"
#include "prx/libSceVideoOut/include/InventoryExports.hpp"
#include "prx/libSceVideoOut/include/Output.hpp"
#include "tests/VideoOutTestEnvironment.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

static constexpr int SYSTEM_USER = 255;
static constexpr int MAIN_BUS = 0;
static constexpr int NO_DEVICE = static_cast<int>(0x80290018u);
static constexpr int INVALID_ADDRESS = static_cast<int>(0x80290002u);
static constexpr std::uint64_t MAIN_OUTPUT = 0x7000;

struct OutputMode {
    std::uint32_t size;
    std::uint8_t encoding;
    std::uint8_t range;
    std::uint8_t colorimetry;
    std::uint8_t depth;
    std::uint64_t refreshRate;
    std::uint64_t resolution;
    std::uint64_t reserved;
};
static_assert(sizeof(OutputMode) == 0x20);

static void Require(bool value, const char* message) {
    if (!value) throw std::logic_error(message);
}

static bool Untouched(const std::array<std::uint8_t, 64>& mode) {
    for (const auto value : mode) {
        if (value != 0xAA) return false;
    }
    return true;
}

static int Run() {
    VideoOutTestEnvironment environment;
    std::array<std::uint8_t, 64> mode{};
    mode.fill(0xAA);
    Require(sceVideoOutGetCurrentOutputMode_(MAIN_OUTPUT, nullptr) == INVALID_ADDRESS, "the main output bus with a null mode did not answer INVALID_ADDRESS");
    Require(sceVideoOutGetCurrentOutputMode_(0x7FFFFFFF, nullptr) == INVALID_ADDRESS, "a value that is no VideoOut handle with a null mode did not answer INVALID_ADDRESS");
    Require(sceVideoOutGetCurrentOutputMode_(0x100000001ull, nullptr) == INVALID_ADDRESS, "a value above 32 bits with a null mode did not answer INVALID_ADDRESS");
    for (const std::uint64_t target : {0ull, 1ull, 0x7001ull, 0x7004ull, 0x7FFFFFFFull, 0x100000001ull}) {
        Require(sceVideoOutGetCurrentOutputMode_(target, mode.data()) == NO_DEVICE, "a value that is not the main output bus did not answer NO_DEVICE");
        Require(Untouched(mode), "a value that is not the main output bus wrote the mode");
    }

    int handle = 0;
    try {
        handle = sceVideoOutOpen(SYSTEM_USER, MAIN_BUS, 0, nullptr);
    } catch (const std::runtime_error& error) {
        if (std::getenv("ANYPS5_REQUIRE_DISPLAY") != nullptr) throw;
        std::printf("skipped, no display or Vulkan device: %s\n", error.what());
        return 77;
    }
    Require(handle > 0, "sceVideoOutOpen failed");
    Require(sceVideoOutGetCurrentOutputMode_(static_cast<std::uint64_t>(handle), mode.data()) == NO_DEVICE, "a VideoOut handle did not answer NO_DEVICE");
    Require(Untouched(mode), "a VideoOut handle wrote the mode");
    Require(sceVideoOutGetCurrentOutputMode_(static_cast<std::uint64_t>(handle + 1), mode.data()) == NO_DEVICE, "a port that is not open did not answer NO_DEVICE");
    Require(Untouched(mode), "a port that is not open wrote the mode");
    Require(sceVideoOutGetCurrentOutputMode_(static_cast<std::uint64_t>(handle), nullptr) == INVALID_ADDRESS, "an open VideoOut handle with a null mode did not answer INVALID_ADDRESS");

    VideoOutOutputStatus status{};
    Require(sceVideoOutGetOutputStatus(handle, &status) == 0, "sceVideoOutGetOutputStatus failed");
    Require(sceVideoOutGetCurrentOutputMode_(MAIN_OUTPUT, mode.data()) == 0, "the main output bus did not answer a mode");
    OutputMode output{};
    std::memcpy(&output, mode.data(), sizeof(output));
    Require(output.size == 0x20, "the output mode size is not 0x20");
    Require(output.encoding == 1, "the output mode encoding is not RGB");
    Require(output.range == 1, "the output mode range is not limited");
    const bool hdr = status.dynamicRange == 2;
    Require(output.colorimetry == (hdr ? 12 : 1), "the output mode colorimetry does not follow the host HDR state");
    Require(output.depth == (hdr ? 0x1e : 0x18), "the output mode depth does not follow the host HDR state");
    Require(output.refreshRate == status.refreshRate, "the output mode refresh rate does not match the output status");
    Require(output.resolution == (status.resolution == 2 ? 0x0c : 0x0b), "the output mode resolution does not match the output status");
    Require(output.reserved == ~0ull, "the output mode reserved field is not filled with ones");
    for (std::size_t offset = sizeof(output); offset < mode.size(); ++offset) {
        Require(mode[offset] == 0xAA, "the output mode wrote past its 32 bytes");
    }

    Require(sceVideoOutClose(handle) == 0, "sceVideoOutClose failed");
    mode.fill(0xAA);
    Require(sceVideoOutGetCurrentOutputMode_(static_cast<std::uint64_t>(handle), mode.data()) == NO_DEVICE, "a closed VideoOut handle did not answer NO_DEVICE");
    Require(Untouched(mode), "a closed handle wrote the mode");
    Require(sceVideoOutGetCurrentOutputMode_(static_cast<std::uint64_t>(handle), nullptr) == INVALID_ADDRESS, "a closed VideoOut handle with a null mode did not answer INVALID_ADDRESS");
    Require(sceVideoOutGetCurrentOutputMode_(MAIN_OUTPUT, mode.data()) == 0, "the main output bus after close did not answer a mode");
    std::memcpy(&output, mode.data(), sizeof(output));
    Require(output.size == 0x20, "the main output mode after close has the wrong size");
    Require(output.refreshRate == 3, "the main output mode after close did not keep the default refresh rate");
    std::puts("sceVideoOutGetCurrentOutputMode_ tests passed");
    return 0;
}

static int RunTests() {
    try {
        return Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}

int main() {
    return RunVideoOutTest<RunTests>();
}
