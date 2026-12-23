#ifndef CORE_LIBS_PRX_LIBKERNEL_INCLUDE_DIRECTMEMORYALIAS_HPP
#define CORE_LIBS_PRX_LIBKERNEL_INCLUDE_DIRECTMEMORYALIAS_HPP

#include <cstddef>
#include <cstdint>

struct DirectMemoryAlias {
    std::uintptr_t address;
    std::uintptr_t alias;
    std::size_t bytes;
};

#endif
