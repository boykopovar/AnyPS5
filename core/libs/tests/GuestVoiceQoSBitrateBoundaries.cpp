#include "prx/libSceVoiceQoS/include/Api.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace {

void Require(bool condition) {
    if (!condition) std::abort();
}

std::int32_t GetAttribute(std::int32_t connection, std::int32_t attribute) {
    std::int32_t value = -1;
    Require(sceVoiceQoSGetConnectionAttribute(connection, attribute, &value, sizeof(value)) == 0);
    return value;
}

void SetAttribute(std::int32_t connection, std::int32_t attribute, std::int32_t value) {
    Require(sceVoiceQoSSetConnectionAttribute(connection, attribute, &value, sizeof(value)) == 0);
}

void Run(std::int32_t appType) {
    constexpr std::int32_t narrowCap = 7300;
    constexpr std::int32_t wideCap = 22533;
    const bool wide = appType == 0x10000000;
    const std::int32_t cap = wide ? wideCap : narrowCap;
    std::vector<std::uint8_t> memory(0x40000);
    Require(sceVoiceQoSInit(memory.data(), static_cast<std::uint32_t>(memory.size()), appType) == 0);

    std::int32_t local = -1;
    std::int32_t remote = -1;
    std::int32_t first = -1;
    std::int32_t second = -1;
    Require(sceVoiceQoSCreateLocalEndpoint(&local, 1, 0, 0) == 0);
    Require(sceVoiceQoSCreateRemoteEndpoint(&remote) == 0);
    Require(sceVoiceQoSConnect(&first, local, remote) == 0 && first == 0);
    Require(sceVoiceQoSConnect(&second, local, remote) == 0 && second == 1);

    struct Boundary {
        std::int32_t request;
        std::int32_t narrow;
        std::int32_t wide;
    };
    constexpr std::array<Boundary, 21> boundaries{{
        {3849, 3850, 3850}, {3850, 3850, 3850}, {3851, 3850, 3850},
        {4649, 3850, 3850}, {4650, 4650, 4650}, {4651, 4650, 4650},
        {5699, 4650, 4650}, {5700, 5700, 5700}, {5701, 5700, 5700},
        {7299, 5700, 5700}, {7300, 7300, 7300}, {7301, 7300, 7300},
        {14399, 7300, 7300}, {14400, 7300, 14400}, {14401, 7300, 14400},
        {15999, 7300, 14400}, {16000, 7300, 16000}, {16001, 7300, 16000},
        {22532, 7300, 16000}, {22533, 7300, 22533}, {22534, 7300, 22533}}};
    for (const Boundary& boundary : boundaries) {
        SetAttribute(first, 9, boundary.request);
        Require(GetAttribute(first, 9) == (wide ? boundary.wide : boundary.narrow));
    }
    Require(GetAttribute(second, 9) == 3850);
    Require(GetAttribute(second, 4) == cap);

    if (wide) {
        SetAttribute(first, 9, 14400);
        Require(GetAttribute(first, 9) == 14400);
        SetAttribute(first, 4, 15999);
        Require(GetAttribute(first, 4) == 15999);
        SetAttribute(first, 9, 16000);
        Require(GetAttribute(first, 9) == 14400);
    }
    SetAttribute(first, 4, cap);
    Require(GetAttribute(first, 4) == cap);
    Require(GetAttribute(first, 9) == (wide ? 14400 : 7300));
    Require(sceVoiceQoSEnd() == 0);
}

}

int main(int argc, char** argv) {
    Require(argc == 2);
    Run(static_cast<std::int32_t>(std::strtoul(argv[1], nullptr, 16)));
    return 0;
}
