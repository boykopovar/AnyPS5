#pragma once
#include <cstdint>
#include <vector>

namespace GuestSockets {

struct HostInterface {
    std::uint32_t index = 0;
    bool multicast = false;
    std::vector<std::uint32_t> addresses;
};

int ReadHostInterfaces(std::vector<HostInterface>& interfaces);

}
