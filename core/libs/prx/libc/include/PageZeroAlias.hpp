#ifndef PRX_LIBC_INCLUDE_PAGE_ZERO_ALIAS_HPP
#define PRX_LIBC_INCLUDE_PAGE_ZERO_ALIAS_HPP

#if !defined(_WIN32)
#include <cstdint>
#include "prx/libc/include/specifics/linux/ElfTypes.hpp"

inline bool IsPageZeroAlias(const dl_phdr_info& image, const Elf64_Phdr& header) noexcept {
    if (header.p_type != PT_LOAD || header.p_vaddr != 0) return false;
    for (std::uint16_t index = 0; index < image.dlpi_phnum; ++index) {
        const auto& other = image.dlpi_phdr[index];
        if (other.p_type == PT_LOAD && other.p_offset == header.p_offset && other.p_vaddr != 0) return true;
    }
    return false;
}

#endif

#endif
