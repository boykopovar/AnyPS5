#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_SCREENSHOT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_SCREENSHOT_HPP

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <string_view>

namespace AgcDriver::Screenshot {

class WriteError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class PixelFormat {
    Bgra8,
    Rgb10Pq,
    Bgr10Pq,
};

bool HdrRequested();
void Request();
bool Take();
std::filesystem::path Write(std::string_view titleId, std::uint32_t width, std::uint32_t height, std::span<const std::byte> pixels, PixelFormat format = PixelFormat::Bgra8);

}

#endif
