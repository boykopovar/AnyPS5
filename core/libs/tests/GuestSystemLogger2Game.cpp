#include "prx/libSceSystemLogger2Game/include/InventoryExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace {

constexpr int invalidArgument = static_cast<int>(0x818c0002u);

void Require(bool value) { if (!value) std::abort(); }

template<typename TCall>
bool Faults(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

void CheckTimestamp() {
    SceSystemLogger2Timestamp timestamp{};
    std::memset(&timestamp, 0xaa, sizeof(timestamp));
    Require(sceSystemLogger2GameGetTimestamp(&timestamp) == 0);
    Require(timestamp.tick >= 62135596800000000ull);
    Require(timestamp.tick % 1000000 == 0);
    Require(std::strcmp(timestamp.clockSource, "secureClock") == 0);
    for (std::size_t index = sizeof("secureClock"); index < sizeof(timestamp.clockSource); ++index) {
        Require(timestamp.clockSource[index] == 0);
    }
}

}

int main() {
    static_assert(sizeof(SceSystemLogger2Timestamp) == 0x30);
    Require(sceSystemLogger2GameGetTimestamp(nullptr) == invalidArgument);
    CheckTimestamp();
    Require(Faults([] { sceSystemLogger2GameGetTimestamp(reinterpret_cast<SceSystemLogger2Timestamp*>(0x10)); }));
    CheckTimestamp();
}
