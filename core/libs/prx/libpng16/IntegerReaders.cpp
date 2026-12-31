#include "prx/libpng16/include/IntegerReaders.hpp"
#include "prx/libc/include/General.hpp"
#include <png.h>

extern "C" {

std::uint16_t APS5_VABI png_get_uint_16_nid_postfix(const std::uint8_t* bytes) {
    std::uint8_t local[2];
    if (!GuestCopyIn_nid_no_patch(local, bytes, sizeof(local))) GuestFault_nid_no_patch(__func__);
    return png_get_uint_16(local);
}

std::uint32_t APS5_VABI png_get_uint_32_nid_postfix(const std::uint8_t* bytes) {
    std::uint8_t local[4];
    if (!GuestCopyIn_nid_no_patch(local, bytes, sizeof(local))) GuestFault_nid_no_patch(__func__);
    return png_get_uint_32(local);
}

}
