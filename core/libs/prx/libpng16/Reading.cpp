#include "prx/libpng16/include/Exports.hpp"
#include "prx/libc/include/General.hpp"
#include <png.h>

extern "C" {

png_uint_32 APS5_VABI png_get_io_chunk_type_nid_postfix(png_const_structp png_ptr) {
    return png_get_io_chunk_type(png_ptr);
}

png_voidp APS5_VABI png_get_io_ptr_nid_postfix(png_const_structp png_ptr) {
    return png_get_io_ptr(png_ptr);
}

png_uint_32 APS5_VABI png_get_io_state_nid_postfix(png_const_structp png_ptr) {
    return png_get_io_state(png_ptr);
}

png_voidp APS5_VABI png_get_progressive_ptr_nid_postfix(png_const_structp png_ptr) {
    return png_get_progressive_ptr(png_ptr);
}

void APS5_VABI png_process_data_nid_postfix(png_structp png_ptr, png_infop info_ptr, png_bytep buffer, size_t buffer_size) {
    png_process_data(png_ptr, info_ptr, buffer, buffer_size);
}

size_t APS5_VABI png_process_data_pause_nid_postfix(png_structp argument0, int save) {
    return png_process_data_pause(argument0, save);
}

png_uint_32 APS5_VABI png_process_data_skip_nid_postfix(png_structp argument0) {
    return png_process_data_skip(argument0);
}

void APS5_VABI png_progressive_combine_row_nid_postfix(png_const_structp png_ptr, png_bytep old_row, png_const_bytep new_row) {
    png_progressive_combine_row(png_ptr, old_row, new_row);
}

void APS5_VABI png_read_end_nid_postfix(png_structp png_ptr, png_infop info_ptr) {
    png_read_end(png_ptr, info_ptr);
}

void APS5_VABI png_read_image_nid_postfix(png_structp png_ptr, png_bytepp image) {
    png_read_image(png_ptr, image);
}

void APS5_VABI png_read_info_nid_postfix(png_structp png_ptr, png_infop info_ptr) {
    png_read_info(png_ptr, info_ptr);
}

void APS5_VABI png_read_png_nid_postfix(png_structp png_ptr, png_infop info_ptr, int transforms, png_voidp params) {
    png_read_png(png_ptr, info_ptr, transforms, params);
}

void APS5_VABI png_read_row_nid_postfix(png_structp png_ptr, png_bytep row, png_bytep display_row) {
    png_read_row(png_ptr, row, display_row);
}

void APS5_VABI png_read_rows_nid_postfix(png_structp png_ptr, png_bytepp row, png_bytepp display_row, png_uint_32 num_rows) {
    png_read_rows(png_ptr, row, display_row, num_rows);
}

void APS5_VABI png_read_update_info_nid_postfix(png_structp png_ptr, png_infop info_ptr) {
    png_read_update_info(png_ptr, info_ptr);
}

void APS5_VABI png_set_progressive_read_fn_nid_postfix(png_structp png_ptr, png_voidp progressive_ptr, png_progressive_info_ptr info_fn, png_progressive_row_ptr row_fn, png_progressive_end_ptr end_fn) {
    png_set_progressive_read_fn(png_ptr, progressive_ptr, info_fn, row_fn, end_fn);
}

void APS5_VABI png_set_read_fn_nid_postfix(png_structp png_ptr, png_voidp io_ptr, png_rw_ptr read_data_fn) {
    png_set_read_fn(png_ptr, io_ptr, read_data_fn);
}

void APS5_VABI png_set_read_status_fn_nid_postfix(png_structp png_ptr, png_read_status_ptr read_row_fn) {
    png_set_read_status_fn(png_ptr, read_row_fn);
}

void APS5_VABI png_set_read_user_chunk_fn_nid_postfix(png_structp png_ptr, png_voidp user_chunk_ptr, png_user_chunk_ptr read_user_chunk_fn) {
    png_set_read_user_chunk_fn(png_ptr, user_chunk_ptr, read_user_chunk_fn);
}

void APS5_VABI png_set_read_user_transform_fn_nid_postfix(png_structp png_ptr, png_user_transform_ptr read_user_transform_fn) {
    png_set_read_user_transform_fn(png_ptr, read_user_transform_fn);
}

int APS5_VABI png_sig_cmp_nid_postfix(png_const_bytep sig, size_t start, size_t num_to_check) {
    if (num_to_check > 8) num_to_check = 8;
    else if (num_to_check < 1) return png_sig_cmp(sig, start, num_to_check);
    if (start > 7) return png_sig_cmp(sig, start, num_to_check);
    if (start + num_to_check > 8) num_to_check = 8 - start;
    png_byte local[8]{};
    if (!GuestCopyIn_nid_no_patch(local + start, sig + start, num_to_check)) GuestFault_nid_no_patch(__func__);
    return png_sig_cmp(local, start, num_to_check);
}

void APS5_VABI png_start_read_image_nid_postfix(png_structp png_ptr) {
    png_start_read_image(png_ptr);
}

}
