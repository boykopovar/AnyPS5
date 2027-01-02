#include "prx/libSceAgcDriver/Graphics/include/ColorTargetTransfer.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include <cstring>

namespace AgcDriver::Graphics {

std::vector<std::byte> ReadColorTarget(const ColorTarget& target, std::span<std::byte> destination) {
    PerformanceTimer timing("ColorTarget.Read");
    const ColorTargetLayout layout(target.extent.width, target.extent.height, target.tileMode, target.elementBytes, target.pipeBankXor);
    Require(target.bytes == layout.Bytes() && destination.size() == layout.LinearBytes(), "color target transfer size mismatch");
    std::vector<std::byte> original(layout.Bytes());
    timing.Mark("allocate");
    GuestMemory::Read(target.address, original, layout.Alignment());
    timing.Mark("guest_read");
    if (ColorTileModeIsLinear(target.tileMode) && layout.Bytes() == layout.LinearBytes()) std::memcpy(destination.data(), original.data(), original.size());
    else layout.Detile(original, destination);
    timing.Mark("detile");
    return original;
}

void WriteColorTarget(const ColorTarget& target, std::span<const std::byte> source, std::span<const std::byte> original) {
    PerformanceTimer timing("ColorTarget.Write");
    const ColorTargetLayout layout(target.extent.width, target.extent.height, target.tileMode, target.elementBytes, target.pipeBankXor);
    Require(target.bytes == layout.Bytes() && source.size() == layout.LinearBytes() && original.size() == layout.Bytes(), "color target transfer size mismatch");
    if (ColorTileModeIsLinear(target.tileMode) && layout.Bytes() == layout.LinearBytes()) {
        GuestMemory::WriteChanged(target.address, source, original);
        return;
    }
    std::vector<std::byte> tiled(original.begin(), original.end());
    timing.Mark("allocate");
    layout.Tile(source, tiled);
    timing.Mark("tile");
    GuestMemory::WriteChanged(target.address, tiled, original);
    timing.Mark("guest_write");
}

}
