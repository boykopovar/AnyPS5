#pragma once

#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}
