#include "prx/libSceVoice/include/Api.hpp"
#include "SceTypes.hpp"

#include <cstddef>
#include <cstdlib>
#include <vector>

namespace {

constexpr std::int32_t ResourceFull = static_cast<std::int32_t>(0x804e0808u);

void Require(bool condition) {
    if (!condition) std::abort();
}

VoicePortParam PcmPort(std::int32_t type, std::uint32_t bytes) {
    VoicePortParam param{};
    param.port_type = type;
    param.pcmaudio.buffer_size = bytes;
    param.pcmaudio.sample_rate = 16000;
    return param;
}

}

int main() {
    VoiceInitParam init{};
    init.app_type = 0x10000000;
    Require(sceVoiceInit(&init, 100) == 0);

    std::vector<std::byte> memory(0x40000);
    VoiceStartParam start{};
    start.container = memory.data();
    start.mem_size = static_cast<std::uint32_t>(memory.size());
    Require(sceVoiceStart(&start) == 0);

    auto inputParam = PcmPort(1, 6144);
    std::uint32_t input = 255;
    Require(sceVoiceCreatePort(&input, &inputParam) == 0 && input < 128);
    auto outputParam = PcmPort(3, 4096);
    std::uint32_t output = 255;
    Require(sceVoiceCreatePort(&output, &outputParam) == 0 && output < 128);

    auto overflowParam = PcmPort(3, 1024);
    std::uint32_t port = 123;
    Require(sceVoiceCreatePort(&port, &overflowParam) == ResourceFull && port == 255);
    Require(sceVoiceDeletePort(output) == 0);

    auto tooLargeParam = PcmPort(3, 4608);
    port = 123;
    Require(sceVoiceCreatePort(&port, &tooLargeParam) == ResourceFull && port == 255);
    VoicePortInfo inputInfo{};
    Require(sceVoiceGetPortInfo(input, &inputInfo) == 0 && inputInfo.port_type == 1);

    auto exactFitParam = PcmPort(3, 4096);
    std::uint32_t exactFit = 255;
    Require(sceVoiceCreatePort(&exactFit, &exactFitParam) == 0 && exactFit < 128);
    Require(sceVoiceGetPortInfo(input, &inputInfo) == 0 && inputInfo.port_type == 1);

    Require(sceVoiceEnd_nid_postfix() == 0);
    return 0;
}
