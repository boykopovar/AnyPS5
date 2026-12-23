#include "prx/libc/include/Api.hpp"
#include <cstddef>
#include <stdexcept>

#include "prx/libc/include/specifics/linux/ElfTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

int APS5_VABI dl_iterate_phdr_nid_postfix(int (*callback)(dl_phdr_info*, std::size_t, void*), void* data) {
    if (callback == nullptr) {
        GuestFault_nid_no_patch(__func__);
    }
#if defined(__linux__) || defined(__APPLE__) || defined(__EMSCRIPTEN__)
    return dl_iterate_phdr(callback, data);
#else
    (void)data;
    throw std::runtime_error("dl_iterate_phdr not available on this platform");
#endif
}

}
