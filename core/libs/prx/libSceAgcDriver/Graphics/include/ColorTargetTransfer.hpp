#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_COLORTARGETTRANSFER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_COLORTARGETTRANSFER_HPP

#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <span>
#include <vector>

namespace AgcDriver::Graphics {

std::vector<std::byte> ReadColorTarget(const ColorTarget& target, std::span<std::byte> destination);
void WriteColorTarget(const ColorTarget& target, std::span<const std::byte> source, std::span<const std::byte> original);

}

#endif
