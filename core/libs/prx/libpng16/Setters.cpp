#include "prx/libpng16/include/Exports.hpp"

extern "C" {

void APS5_VABI png_set_IHDR_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_uint_32 width, png_uint_32 height, int bit_depth, int color_type, int interlace_method, int compression_method, int filter_method) {
    png_set_IHDR(png_ptr, info_ptr, width, height, bit_depth, color_type, interlace_method, compression_method, filter_method);
}

void APS5_VABI png_set_PLTE_nid_postfix(png_structrp png_ptr, png_inforp info_ptr, png_const_colorp palette, int num_palette) {
    png_set_PLTE(png_ptr, info_ptr, palette, num_palette);
}

void APS5_VABI png_set_add_alpha_nid_postfix(png_structrp png_ptr, png_uint_32 filler, int flags) {
    png_set_add_alpha(png_ptr, filler, flags);
}

void APS5_VABI png_set_alpha_mode_nid_postfix(png_structrp png_ptr, int mode, double output_gamma) {
    png_set_alpha_mode(png_ptr, mode, output_gamma);
}

void APS5_VABI png_set_alpha_mode_fixed_nid_postfix(png_structrp png_ptr, int mode, png_fixed_point output_gamma) {
    png_set_alpha_mode_fixed(png_ptr, mode, output_gamma);
}

void APS5_VABI png_set_bKGD_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_color_16p background) {
    png_set_bKGD(png_ptr, info_ptr, background);
}

void APS5_VABI png_set_background_nid_postfix(png_structrp png_ptr, png_const_color_16p background_color, int background_gamma_code, int need_expand, double background_gamma) {
    png_set_background(png_ptr, background_color, background_gamma_code, need_expand, background_gamma);
}

void APS5_VABI png_set_background_fixed_nid_postfix(png_structrp png_ptr, png_const_color_16p background_color, int background_gamma_code, int need_expand, png_fixed_point background_gamma) {
    png_set_background_fixed(png_ptr, background_color, background_gamma_code, need_expand, background_gamma);
}

void APS5_VABI png_set_bgr_nid_postfix(png_structrp png_ptr) {
    png_set_bgr(png_ptr);
}

void APS5_VABI png_set_cHRM_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, double white_x, double white_y, double red_x, double red_y, double green_x, double green_y, double blue_x, double blue_y) {
    png_set_cHRM(png_ptr, info_ptr, white_x, white_y, red_x, red_y, green_x, green_y, blue_x, blue_y);
}

void APS5_VABI png_set_cHRM_XYZ_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, double red_X, double red_Y, double red_Z, double green_X, double green_Y, double green_Z, double blue_X, double blue_Y, double blue_Z) {
    png_set_cHRM_XYZ(png_ptr, info_ptr, red_X, red_Y, red_Z, green_X, green_Y, green_Z, blue_X, blue_Y, blue_Z);
}

void APS5_VABI png_set_cHRM_XYZ_fixed_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_fixed_point int_red_X, png_fixed_point int_red_Y, png_fixed_point int_red_Z, png_fixed_point int_green_X, png_fixed_point int_green_Y, png_fixed_point int_green_Z, png_fixed_point int_blue_X, png_fixed_point int_blue_Y, png_fixed_point int_blue_Z) {
    png_set_cHRM_XYZ_fixed(png_ptr, info_ptr, int_red_X, int_red_Y, int_red_Z, int_green_X, int_green_Y, int_green_Z, int_blue_X, int_blue_Y, int_blue_Z);
}

void APS5_VABI png_set_cHRM_fixed_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_fixed_point int_white_x, png_fixed_point int_white_y, png_fixed_point int_red_x, png_fixed_point int_red_y, png_fixed_point int_green_x, png_fixed_point int_green_y, png_fixed_point int_blue_x, png_fixed_point int_blue_y) {
    png_set_cHRM_fixed(png_ptr, info_ptr, int_white_x, int_white_y, int_red_x, int_red_y, int_green_x, int_green_y, int_blue_x, int_blue_y);
}

void APS5_VABI png_set_check_for_invalid_index_nid_postfix(png_structrp png_ptr, int allowed) {
    png_set_check_for_invalid_index(png_ptr, allowed);
}

void APS5_VABI png_set_chunk_cache_max_nid_postfix(png_structrp png_ptr, png_uint_32 user_chunk_cache_max) {
    png_set_chunk_cache_max(png_ptr, user_chunk_cache_max);
}

void APS5_VABI png_set_crc_action_nid_postfix(png_structrp png_ptr, int crit_action, int ancil_action) {
    png_set_crc_action(png_ptr, crit_action, ancil_action);
}

void APS5_VABI png_set_eXIf_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_bytep exif) {
    png_set_eXIf(png_ptr, info_ptr, exif);
}

void APS5_VABI png_set_eXIf_1_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_uint_32 num_exif, png_bytep exif) {
    png_set_eXIf_1(png_ptr, info_ptr, num_exif, exif);
}

void APS5_VABI png_set_expand_nid_postfix(png_structrp png_ptr) {
    png_set_expand(png_ptr);
}

void APS5_VABI png_set_expand_16_nid_postfix(png_structrp png_ptr) {
    png_set_expand_16(png_ptr);
}

void APS5_VABI png_set_expand_gray_1_2_4_to_8_nid_postfix(png_structrp png_ptr) {
    png_set_expand_gray_1_2_4_to_8(png_ptr);
}

void APS5_VABI png_set_filler_nid_postfix(png_structrp png_ptr, png_uint_32 filler, int flags) {
    png_set_filler(png_ptr, filler, flags);
}

void APS5_VABI png_set_gAMA_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, double file_gamma) {
    png_set_gAMA(png_ptr, info_ptr, file_gamma);
}

void APS5_VABI png_set_gAMA_fixed_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_fixed_point int_file_gamma) {
    png_set_gAMA_fixed(png_ptr, info_ptr, int_file_gamma);
}

void APS5_VABI png_set_gamma_nid_postfix(png_structrp png_ptr, double screen_gamma, double override_file_gamma) {
    png_set_gamma(png_ptr, screen_gamma, override_file_gamma);
}

void APS5_VABI png_set_gamma_fixed_nid_postfix(png_structrp png_ptr, png_fixed_point screen_gamma, png_fixed_point override_file_gamma) {
    png_set_gamma_fixed(png_ptr, screen_gamma, override_file_gamma);
}

void APS5_VABI png_set_gray_to_rgb_nid_postfix(png_structrp png_ptr) {
    png_set_gray_to_rgb(png_ptr);
}

void APS5_VABI png_set_hIST_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_uint_16p hist) {
    png_set_hIST(png_ptr, info_ptr, hist);
}

void APS5_VABI png_set_iCCP_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_charp name, int compression_type, png_const_bytep profile, png_uint_32 proflen) {
    png_set_iCCP(png_ptr, info_ptr, name, compression_type, profile, proflen);
}

int APS5_VABI png_set_interlace_handling_nid_postfix(png_structrp png_ptr) {
    return png_set_interlace_handling(png_ptr);
}

void APS5_VABI png_set_invalid_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int mask) {
    png_set_invalid(png_ptr, info_ptr, mask);
}

void APS5_VABI png_set_invert_alpha_nid_postfix(png_structrp png_ptr) {
    png_set_invert_alpha(png_ptr);
}

void APS5_VABI png_set_invert_mono_nid_postfix(png_structrp png_ptr) {
    png_set_invert_mono(png_ptr);
}

void APS5_VABI png_set_keep_unknown_chunks_nid_postfix(png_structrp png_ptr, int keep, png_const_bytep chunk_list, int num_chunks) {
    png_set_keep_unknown_chunks(png_ptr, keep, chunk_list, num_chunks);
}

void APS5_VABI png_set_oFFs_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_int_32 offset_x, png_int_32 offset_y, int unit_type) {
    png_set_oFFs(png_ptr, info_ptr, offset_x, offset_y, unit_type);
}

int APS5_VABI png_set_option_nid_postfix(png_structrp png_ptr, int option, int onoff) {
    return png_set_option(png_ptr, option, onoff);
}

void APS5_VABI png_set_pCAL_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_charp purpose, png_int_32 X0, png_int_32 X1, int type, int nparams, png_const_charp units, png_charpp params) {
    png_set_pCAL(png_ptr, info_ptr, purpose, X0, X1, type, nparams, units, params);
}

void APS5_VABI png_set_pHYs_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_uint_32 res_x, png_uint_32 res_y, int unit_type) {
    png_set_pHYs(png_ptr, info_ptr, res_x, res_y, unit_type);
}

void APS5_VABI png_set_packing_nid_postfix(png_structrp png_ptr) {
    png_set_packing(png_ptr);
}

void APS5_VABI png_set_packswap_nid_postfix(png_structrp png_ptr) {
    png_set_packswap(png_ptr);
}

void APS5_VABI png_set_palette_to_rgb_nid_postfix(png_structrp png_ptr) {
    png_set_palette_to_rgb(png_ptr);
}

void APS5_VABI png_set_quantize_nid_postfix(png_structrp png_ptr, png_colorp palette, int num_palette, int maximum_colors, png_const_uint_16p histogram, int full_quantize) {
    png_set_quantize(png_ptr, palette, num_palette, maximum_colors, histogram, full_quantize);
}

void APS5_VABI png_set_rgb_to_gray_nid_postfix(png_structrp png_ptr, int error_action, double red, double green) {
    png_set_rgb_to_gray(png_ptr, error_action, red, green);
}

void APS5_VABI png_set_rgb_to_gray_fixed_nid_postfix(png_structrp png_ptr, int error_action, png_fixed_point red, png_fixed_point green) {
    png_set_rgb_to_gray_fixed(png_ptr, error_action, red, green);
}

void APS5_VABI png_set_rows_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_bytepp row_pointers) {
    png_set_rows(png_ptr, info_ptr, row_pointers);
}

void APS5_VABI png_set_sBIT_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_color_8p sig_bit) {
    png_set_sBIT(png_ptr, info_ptr, sig_bit);
}

void APS5_VABI png_set_sCAL_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int unit, double width, double height) {
    png_set_sCAL(png_ptr, info_ptr, unit, width, height);
}

void APS5_VABI png_set_sCAL_fixed_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int unit, png_fixed_point width, png_fixed_point height) {
    png_set_sCAL_fixed(png_ptr, info_ptr, unit, width, height);
}

void APS5_VABI png_set_sCAL_s_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int unit, png_const_charp swidth, png_const_charp sheight) {
    png_set_sCAL_s(png_ptr, info_ptr, unit, swidth, sheight);
}

void APS5_VABI png_set_sPLT_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_sPLT_tp entries, int nentries) {
    png_set_sPLT(png_ptr, info_ptr, entries, nentries);
}

void APS5_VABI png_set_sRGB_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int srgb_intent) {
    png_set_sRGB(png_ptr, info_ptr, srgb_intent);
}

void APS5_VABI png_set_sRGB_gAMA_and_cHRM_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int srgb_intent) {
    png_set_sRGB_gAMA_and_cHRM(png_ptr, info_ptr, srgb_intent);
}

void APS5_VABI png_set_scale_16_nid_postfix(png_structrp png_ptr) {
    png_set_scale_16(png_ptr);
}

void APS5_VABI png_set_shift_nid_postfix(png_structrp png_ptr, png_const_color_8p true_bits) {
    png_set_shift(png_ptr, true_bits);
}

void APS5_VABI png_set_sig_bytes_nid_postfix(png_structrp png_ptr, int num_bytes) {
    png_set_sig_bytes(png_ptr, num_bytes);
}

void APS5_VABI png_set_strip_16_nid_postfix(png_structrp png_ptr) {
    png_set_strip_16(png_ptr);
}

void APS5_VABI png_set_strip_alpha_nid_postfix(png_structrp png_ptr) {
    png_set_strip_alpha(png_ptr);
}

void APS5_VABI png_set_swap_nid_postfix(png_structrp png_ptr) {
    png_set_swap(png_ptr);
}

void APS5_VABI png_set_swap_alpha_nid_postfix(png_structrp png_ptr) {
    png_set_swap_alpha(png_ptr);
}

void APS5_VABI png_set_tIME_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_timep mod_time) {
    png_set_tIME(png_ptr, info_ptr, mod_time);
}

void APS5_VABI png_set_tRNS_nid_postfix(png_structrp png_ptr, png_inforp info_ptr, png_const_bytep trans_alpha, int num_trans, png_const_color_16p trans_color) {
    png_set_tRNS(png_ptr, info_ptr, trans_alpha, num_trans, trans_color);
}

void APS5_VABI png_set_tRNS_to_alpha_nid_postfix(png_structrp png_ptr) {
    png_set_tRNS_to_alpha(png_ptr);
}

void APS5_VABI png_set_text_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_textp text_ptr, int num_text) {
    png_set_text(png_ptr, info_ptr, text_ptr, num_text);
}

void APS5_VABI png_set_unknown_chunk_location_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int chunk, int location) {
    png_set_unknown_chunk_location(png_ptr, info_ptr, chunk, location);
}

void APS5_VABI png_set_unknown_chunks_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_const_unknown_chunkp unknowns, int num_unknowns) {
    png_set_unknown_chunks(png_ptr, info_ptr, unknowns, num_unknowns);
}

void APS5_VABI png_set_user_limits_nid_postfix(png_structrp png_ptr, png_uint_32 user_width_max, png_uint_32 user_height_max) {
    png_set_user_limits(png_ptr, user_width_max, user_height_max);
}

void APS5_VABI png_set_user_transform_info_nid_postfix(png_structrp png_ptr, png_voidp user_transform_ptr, int user_transform_depth, int user_transform_channels) {
    png_set_user_transform_info(png_ptr, user_transform_ptr, user_transform_depth, user_transform_channels);
}

}
