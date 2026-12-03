#include "prx/libpng16/include/Exports.hpp"

extern "C" {

size_t APS5_VABI png_get_compression_buffer_size_nid_postfix(png_const_structrp png_ptr) {
    return png_get_compression_buffer_size(png_ptr);
}

png_byte APS5_VABI png_get_compression_type_nid_postfix(png_const_structrp png_ptr, png_const_inforp info_ptr) {
    return png_get_compression_type(png_ptr, info_ptr);
}

png_byte APS5_VABI png_get_filter_type_nid_postfix(png_const_structrp png_ptr, png_const_inforp info_ptr) {
    return png_get_filter_type(png_ptr, info_ptr);
}

void APS5_VABI png_init_io_nid_postfix(png_structrp png_ptr, FILE *fp) {
    png_init_io(png_ptr, fp);
}

void APS5_VABI png_set_compression_buffer_size_nid_postfix(png_structrp png_ptr, size_t size) {
    png_set_compression_buffer_size(png_ptr, size);
}

void APS5_VABI png_set_compression_level_nid_postfix(png_structrp png_ptr, int level) {
    png_set_compression_level(png_ptr, level);
}

void APS5_VABI png_set_compression_method_nid_postfix(png_structrp png_ptr, int method) {
    png_set_compression_method(png_ptr, method);
}

void APS5_VABI png_set_compression_strategy_nid_postfix(png_structrp png_ptr, int strategy) {
    png_set_compression_strategy(png_ptr, strategy);
}

void APS5_VABI png_set_compression_window_bits_nid_postfix(png_structrp png_ptr, int window_bits) {
    png_set_compression_window_bits(png_ptr, window_bits);
}

void APS5_VABI png_set_filter_nid_postfix(png_structrp png_ptr, int method, int filters) {
    png_set_filter(png_ptr, method, filters);
}

void APS5_VABI png_set_filter_heuristics_nid_postfix(png_structrp png_ptr, int heuristic_method, int num_weights, png_const_doublep filter_weights, png_const_doublep filter_costs) {
    png_set_filter_heuristics(png_ptr, heuristic_method, num_weights, filter_weights, filter_costs);
}

void APS5_VABI png_set_filter_heuristics_fixed_nid_postfix(png_structrp png_ptr, int heuristic_method, int num_weights, png_const_fixed_point_p filter_weights, png_const_fixed_point_p filter_costs) {
    png_set_filter_heuristics_fixed(png_ptr, heuristic_method, num_weights, filter_weights, filter_costs);
}

void APS5_VABI png_set_flush_nid_postfix(png_structrp png_ptr, int nrows) {
    png_set_flush(png_ptr, nrows);
}

void APS5_VABI png_set_text_compression_level_nid_postfix(png_structrp png_ptr, int level) {
    png_set_text_compression_level(png_ptr, level);
}

void APS5_VABI png_set_text_compression_method_nid_postfix(png_structrp png_ptr, int method) {
    png_set_text_compression_method(png_ptr, method);
}

void APS5_VABI png_set_text_compression_strategy_nid_postfix(png_structrp png_ptr, int strategy) {
    png_set_text_compression_strategy(png_ptr, strategy);
}

void APS5_VABI png_set_text_compression_window_bits_nid_postfix(png_structrp png_ptr, int window_bits) {
    png_set_text_compression_window_bits(png_ptr, window_bits);
}

void APS5_VABI png_set_write_fn_nid_postfix(png_structrp png_ptr, png_voidp io_ptr, png_rw_ptr write_data_fn, png_flush_ptr output_flush_fn) {
    png_set_write_fn(png_ptr, io_ptr, write_data_fn, output_flush_fn);
}

void APS5_VABI png_set_write_status_fn_nid_postfix(png_structrp png_ptr, png_write_status_ptr write_row_fn) {
    png_set_write_status_fn(png_ptr, write_row_fn);
}

void APS5_VABI png_set_write_user_transform_fn_nid_postfix(png_structrp png_ptr, png_user_transform_ptr write_user_transform_fn) {
    png_set_write_user_transform_fn(png_ptr, write_user_transform_fn);
}

void APS5_VABI png_write_chunk_nid_postfix(png_structrp png_ptr, png_const_bytep chunk_name, png_const_bytep data, size_t length) {
    png_write_chunk(png_ptr, chunk_name, data, length);
}

void APS5_VABI png_write_chunk_data_nid_postfix(png_structrp png_ptr, png_const_bytep data, size_t length) {
    png_write_chunk_data(png_ptr, data, length);
}

void APS5_VABI png_write_chunk_end_nid_postfix(png_structrp png_ptr) {
    png_write_chunk_end(png_ptr);
}

void APS5_VABI png_write_chunk_start_nid_postfix(png_structrp png_ptr, png_const_bytep chunk_name, png_uint_32 length) {
    png_write_chunk_start(png_ptr, chunk_name, length);
}

void APS5_VABI png_write_end_nid_postfix(png_structrp png_ptr, png_inforp info_ptr) {
    png_write_end(png_ptr, info_ptr);
}

void APS5_VABI png_write_flush_nid_postfix(png_structrp png_ptr) {
    png_write_flush(png_ptr);
}

void APS5_VABI png_write_image_nid_postfix(png_structrp png_ptr, png_bytepp image) {
    png_write_image(png_ptr, image);
}

void APS5_VABI png_write_info_nid_postfix(png_structrp png_ptr, png_const_inforp info_ptr) {
    png_write_info(png_ptr, info_ptr);
}

void APS5_VABI png_write_info_before_PLTE_nid_postfix(png_structrp png_ptr, png_const_inforp info_ptr) {
    png_write_info_before_PLTE(png_ptr, info_ptr);
}

void APS5_VABI png_write_png_nid_postfix(png_structrp png_ptr, png_inforp info_ptr, int transforms, png_voidp params) {
    png_write_png(png_ptr, info_ptr, transforms, params);
}

void APS5_VABI png_write_row_nid_postfix(png_structrp png_ptr, png_const_bytep row) {
    png_write_row(png_ptr, row);
}

void APS5_VABI png_write_rows_nid_postfix(png_structrp png_ptr, png_bytepp row, png_uint_32 num_rows) {
    png_write_rows(png_ptr, row, num_rows);
}

void APS5_VABI png_write_sig_nid_postfix(png_structrp png_ptr) {
    png_write_sig(png_ptr);
}

}
