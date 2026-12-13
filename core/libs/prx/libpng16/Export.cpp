#include "prx/libpng16/include/Exports.hpp"
#include <png.h>

extern "C" {

png_uint_32 APS5_VABI png_access_version_number_nid_postfix() {
    return png_access_version_number();
}

void APS5_VABI png_build_grayscale_palette_nid_postfix(int bit_depth, png_colorp palette) {
    png_build_grayscale_palette(bit_depth, palette);
}

void APS5_VABI png_convert_from_struct_tm_nid_postfix(png_timep ptime, const std::tm *ttime) {
    png_convert_from_struct_tm(ptime, ttime);
}

void APS5_VABI png_convert_from_time_t_nid_postfix(png_timep ptime, time_t ttime) {
    png_convert_from_time_t(ptime, ttime);
}

png_const_charp APS5_VABI png_convert_to_rfc1123_nid_postfix(png_structp png_ptr, png_const_timep ptime) {
    return png_convert_to_rfc1123(png_ptr, ptime);
}

int APS5_VABI png_convert_to_rfc1123_buffer_nid_postfix(char *out, png_const_timep ptime) {
    return png_convert_to_rfc1123_buffer(out, ptime);
}

int APS5_VABI png_handle_as_unknown_nid_postfix(png_const_structp png_ptr, png_const_bytep chunk_name) {
    return png_handle_as_unknown(png_ptr, chunk_name);
}

void APS5_VABI png_info_init_3_nid_postfix(png_infopp info_ptr, size_t png_info_struct_size) {
    png_info_init_3(info_ptr, png_info_struct_size);
}

png_uint_32 APS5_VABI png_permit_mng_features_nid_postfix(png_structp png_ptr, png_uint_32 mng_features_permitted) {
    return png_permit_mng_features(png_ptr, mng_features_permitted);
}

int APS5_VABI png_reset_zstream_nid_postfix(png_structp png_ptr) {
    return png_reset_zstream(png_ptr);
}

void APS5_VABI png_save_int_32_nid_postfix(png_bytep buf, png_int_32 i) {
    png_save_int_32(buf, i);
}

void APS5_VABI png_save_uint_16_nid_postfix(png_bytep buf, unsigned int i) {
    png_save_uint_16(buf, i);
}

void APS5_VABI png_save_uint_32_nid_postfix(png_bytep buf, png_uint_32 i) {
    png_save_uint_32(buf, i);
}

}
