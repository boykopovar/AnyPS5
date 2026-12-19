#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_FILEBACKEDPAGES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_FILEBACKEDPAGES_HPP

#include <cstddef>
#include <cstdint>
#include <span>

namespace AgcDriver::Graphics {

struct FileBackedReleaseTotals {
    std::uint64_t releases = 0;
    std::uint64_t bytes = 0;
    std::uint64_t refused = 0;
};

std::uint64_t ReleaseFileBackedPages(std::span<const std::byte> bytes) noexcept;
FileBackedReleaseTotals FileBackedReleases() noexcept;

}

#endif
