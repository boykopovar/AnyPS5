#include "prx/libSceAgc/Acb/include/Control.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"
#include "prx/libSceAgc/Command/include/RegisterDefaults.hpp"
#include <algorithm>
#include <limits>

extern "C" {

std::uint32_t* APS5_VABI sceAgcAcbInitializeDefaultHardwareState(CommandBuffer* buffer) {
    const auto commands = Agc::Command::GetDefaultComputeCommands();
    if (commands.empty()) return nullptr;
    Agc::Command::Require(buffer != nullptr, __func__, "null command buffer");
    const auto count = static_cast<std::uint32_t>(commands.size());
    if (Agc::Command::AvailableWords(*buffer, __func__) < count) {
        if (buffer->callback == nullptr || count > std::numeric_limits<std::uint32_t>::max() - buffer->reserved_dw) return nullptr;
        if (!buffer->callback(buffer, count + buffer->reserved_dw, buffer->user_data) || Agc::Command::AvailableWords(*buffer, __func__) < count) return nullptr;
    }
    auto* output = Agc::Command::Allocate(buffer, count, __func__);
    std::copy(commands.begin(), commands.end(), output);
    return output;
}

}
