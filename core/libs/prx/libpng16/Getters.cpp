#include "prx/libpng16/include/Exports.hpp"
#include "prx/libc/include/General.hpp"
#include <png.h>

extern "C" {

png_uint_32 APS5_VABI png_get_IHDR_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_uint_32 *width, png_uint_32 *height, int *bit_depth, int *color_type, int *interlace_method, int *compression_method, int *filter_method) {
    return png_get_IHDR(png_ptr, info_ptr, width, height, bit_depth, color_type, interlace_method, compression_method, filter_method);
}

png_uint_32 APS5_VABI png_get_PLTE_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_colorp *palette, int *num_palette) {
    return png_get_PLTE(png_ptr, info_ptr, palette, num_palette);
}

png_uint_32 APS5_VABI png_get_bKGD_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_color_16p *background) {
    return png_get_bKGD(png_ptr, info_ptr, background);
}

png_byte APS5_VABI png_get_bit_depth_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_bit_depth(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_cHRM_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, double *white_x, double *white_y, double *red_x, double *red_y, double *green_x, double *green_y, double *blue_x, double *blue_y) {
    return png_get_cHRM(png_ptr, info_ptr, white_x, white_y, red_x, red_y, green_x, green_y, blue_x, blue_y);
}

png_uint_32 APS5_VABI png_get_cHRM_XYZ_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, double *red_X, double *red_Y, double *red_Z, double *green_X, double *green_Y, double *green_Z, double *blue_X, double *blue_Y, double *blue_Z) {
    return png_get_cHRM_XYZ(png_ptr, info_ptr, red_X, red_Y, red_Z, green_X, green_Y, green_Z, blue_X, blue_Y, blue_Z);
}

png_uint_32 APS5_VABI png_get_cHRM_XYZ_fixed_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_fixed_point *int_red_X, png_fixed_point *int_red_Y, png_fixed_point *int_red_Z, png_fixed_point *int_green_X, png_fixed_point *int_green_Y, png_fixed_point *int_green_Z, png_fixed_point *int_blue_X, png_fixed_point *int_blue_Y, png_fixed_point *int_blue_Z) {
    return png_get_cHRM_XYZ_fixed(png_ptr, info_ptr, int_red_X, int_red_Y, int_red_Z, int_green_X, int_green_Y, int_green_Z, int_blue_X, int_blue_Y, int_blue_Z);
}

png_uint_32 APS5_VABI png_get_cHRM_fixed_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_fixed_point *int_white_x, png_fixed_point *int_white_y, png_fixed_point *int_red_x, png_fixed_point *int_red_y, png_fixed_point *int_green_x, png_fixed_point *int_green_y, png_fixed_point *int_blue_x, png_fixed_point *int_blue_y) {
    return png_get_cHRM_fixed(png_ptr, info_ptr, int_white_x, int_white_y, int_red_x, int_red_y, int_green_x, int_green_y, int_blue_x, int_blue_y);
}

png_byte APS5_VABI png_get_channels_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_channels(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_chunk_cache_max_nid_postfix(png_const_structp png_ptr) {
    return png_get_chunk_cache_max(png_ptr);
}

png_byte APS5_VABI png_get_color_type_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_color_type(png_ptr, info_ptr);
}

png_const_charp APS5_VABI png_get_copyright_nid_postfix(png_const_structp png_ptr) {
    return png_get_copyright(png_ptr);
}

png_byte APS5_VABI png_get_current_pass_number_nid_postfix(png_const_structp argument0) {
    return png_get_current_pass_number(argument0);
}

png_uint_32 APS5_VABI png_get_current_row_number_nid_postfix(png_const_structp argument0) {
    return png_get_current_row_number(argument0);
}

png_uint_32 APS5_VABI png_get_eXIf_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_bytep *exif) {
    return png_get_eXIf(png_ptr, info_ptr, exif);
}

png_uint_32 APS5_VABI png_get_eXIf_1_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_uint_32 *num_exif, png_bytep *exif) {
    return png_get_eXIf_1(png_ptr, info_ptr, num_exif, exif);
}

png_uint_32 APS5_VABI png_get_gAMA_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, double *file_gamma) {
    return png_get_gAMA(png_ptr, info_ptr, file_gamma);
}

png_uint_32 APS5_VABI png_get_gAMA_fixed_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_fixed_point *int_file_gamma) {
    return png_get_gAMA_fixed(png_ptr, info_ptr, int_file_gamma);
}

png_uint_32 APS5_VABI png_get_hIST_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_uint_16p *hist) {
    return png_get_hIST(png_ptr, info_ptr, hist);
}

png_const_charp APS5_VABI png_get_header_ver_nid_postfix(png_const_structp png_ptr) {
    return png_get_header_ver(png_ptr);
}

png_const_charp APS5_VABI png_get_header_version_nid_postfix(png_const_structp png_ptr) {
    return png_get_header_version(png_ptr);
}

png_uint_32 APS5_VABI png_get_iCCP_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_charpp name, int *compression_type, png_bytepp profile, png_uint_32 *proflen) {
    return png_get_iCCP(png_ptr, info_ptr, name, compression_type, profile, proflen);
}

png_uint_32 APS5_VABI png_get_image_height_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_image_height(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_image_width_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_image_width(png_ptr, info_ptr);
}

png_int_32 APS5_VABI png_get_int_32_nid_postfix(png_const_bytep buf) {
    png_byte local[4];
    if (!GuestCopyIn_nid_no_patch(local, buf, sizeof(local))) GuestFault_nid_no_patch(__func__);
    return png_get_int_32(local);
}

png_byte APS5_VABI png_get_interlace_type_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_interlace_type(png_ptr, info_ptr);
}

png_const_charp APS5_VABI png_get_libpng_ver_nid_postfix(png_const_structp png_ptr) {
    return png_get_libpng_ver(png_ptr);
}

png_uint_32 APS5_VABI png_get_oFFs_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_int_32 *offset_x, png_int_32 *offset_y, int *unit_type) {
    return png_get_oFFs(png_ptr, info_ptr, offset_x, offset_y, unit_type);
}

png_uint_32 APS5_VABI png_get_pCAL_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_charp *purpose, png_int_32 *X0, png_int_32 *X1, int *type, int *nparams, png_charp *units, png_charpp *params) {
    return png_get_pCAL(png_ptr, info_ptr, purpose, X0, X1, type, nparams, units, params);
}

png_uint_32 APS5_VABI png_get_pHYs_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_uint_32 *res_x, png_uint_32 *res_y, int *unit_type) {
    return png_get_pHYs(png_ptr, info_ptr, res_x, res_y, unit_type);
}

png_uint_32 APS5_VABI png_get_pHYs_dpi_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_uint_32 *res_x, png_uint_32 *res_y, int *unit_type) {
    return png_get_pHYs_dpi(png_ptr, info_ptr, res_x, res_y, unit_type);
}

int APS5_VABI png_get_palette_max_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_palette_max(png_ptr, info_ptr);
}

float APS5_VABI png_get_pixel_aspect_ratio_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_pixel_aspect_ratio(png_ptr, info_ptr);
}

png_fixed_point APS5_VABI png_get_pixel_aspect_ratio_fixed_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_pixel_aspect_ratio_fixed(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_pixels_per_inch_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_pixels_per_inch(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_pixels_per_meter_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_pixels_per_meter(png_ptr, info_ptr);
}

png_byte APS5_VABI png_get_rgb_to_gray_status_nid_postfix(png_const_structp png_ptr) {
    return png_get_rgb_to_gray_status(png_ptr);
}

size_t APS5_VABI png_get_rowbytes_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_rowbytes(png_ptr, info_ptr);
}

png_bytepp APS5_VABI png_get_rows_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_rows(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_sBIT_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_color_8p *sig_bit) {
    return png_get_sBIT(png_ptr, info_ptr, sig_bit);
}

png_uint_32 APS5_VABI png_get_sCAL_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, int *unit, double *width, double *height) {
    return png_get_sCAL(png_ptr, info_ptr, unit, width, height);
}

png_uint_32 APS5_VABI png_get_sCAL_fixed_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, int *unit, png_fixed_point *width, png_fixed_point *height) {
    return png_get_sCAL_fixed(png_ptr, info_ptr, unit, width, height);
}

png_uint_32 APS5_VABI png_get_sCAL_s_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, int *unit, png_charpp swidth, png_charpp sheight) {
    return png_get_sCAL_s(png_ptr, info_ptr, unit, swidth, sheight);
}

int APS5_VABI png_get_sPLT_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_sPLT_tpp entries) {
    return png_get_sPLT(png_ptr, info_ptr, entries);
}

png_uint_32 APS5_VABI png_get_sRGB_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, int *file_srgb_intent) {
    return png_get_sRGB(png_ptr, info_ptr, file_srgb_intent);
}

png_const_bytep APS5_VABI png_get_signature_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_signature(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_tIME_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_timep *mod_time) {
    return png_get_tIME(png_ptr, info_ptr, mod_time);
}

png_uint_32 APS5_VABI png_get_tRNS_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_bytep *trans_alpha, int *num_trans, png_color_16p *trans_color) {
    return png_get_tRNS(png_ptr, info_ptr, trans_alpha, num_trans, trans_color);
}

int APS5_VABI png_get_text_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_textp *text_ptr, int *num_text) {
    return png_get_text(png_ptr, info_ptr, text_ptr, num_text);
}

png_uint_32 APS5_VABI png_get_uint_31_nid_postfix(png_const_structp png_ptr, png_const_bytep buf) {
    return png_get_uint_31(png_ptr, buf);
}

int APS5_VABI png_get_unknown_chunks_nid_postfix(png_const_structp png_ptr, png_infop info_ptr, png_unknown_chunkpp entries) {
    return png_get_unknown_chunks(png_ptr, info_ptr, entries);
}

png_voidp APS5_VABI png_get_user_chunk_ptr_nid_postfix(png_const_structp png_ptr) {
    return png_get_user_chunk_ptr(png_ptr);
}

png_uint_32 APS5_VABI png_get_user_height_max_nid_postfix(png_const_structp png_ptr) {
    return png_get_user_height_max(png_ptr);
}

png_voidp APS5_VABI png_get_user_transform_ptr_nid_postfix(png_const_structp png_ptr) {
    return png_get_user_transform_ptr(png_ptr);
}

png_uint_32 APS5_VABI png_get_user_width_max_nid_postfix(png_const_structp png_ptr) {
    return png_get_user_width_max(png_ptr);
}

png_uint_32 APS5_VABI png_get_valid_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr, png_uint_32 flag) {
    return png_get_valid(png_ptr, info_ptr, flag);
}

float APS5_VABI png_get_x_offset_inches_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_x_offset_inches(png_ptr, info_ptr);
}

png_fixed_point APS5_VABI png_get_x_offset_inches_fixed_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_x_offset_inches_fixed(png_ptr, info_ptr);
}

png_int_32 APS5_VABI png_get_x_offset_microns_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_x_offset_microns(png_ptr, info_ptr);
}

png_int_32 APS5_VABI png_get_x_offset_pixels_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_x_offset_pixels(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_x_pixels_per_inch_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_x_pixels_per_inch(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_x_pixels_per_meter_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_x_pixels_per_meter(png_ptr, info_ptr);
}

float APS5_VABI png_get_y_offset_inches_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_y_offset_inches(png_ptr, info_ptr);
}

png_fixed_point APS5_VABI png_get_y_offset_inches_fixed_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_y_offset_inches_fixed(png_ptr, info_ptr);
}

png_int_32 APS5_VABI png_get_y_offset_microns_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_y_offset_microns(png_ptr, info_ptr);
}

png_int_32 APS5_VABI png_get_y_offset_pixels_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_y_offset_pixels(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_y_pixels_per_inch_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_y_pixels_per_inch(png_ptr, info_ptr);
}

png_uint_32 APS5_VABI png_get_y_pixels_per_meter_nid_postfix(png_const_structp png_ptr, png_const_infop info_ptr) {
    return png_get_y_pixels_per_meter(png_ptr, info_ptr);
}

}
