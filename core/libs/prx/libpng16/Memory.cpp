#include "prx/libpng16/include/Exports.hpp"

extern "C" {

png_voidp APS5_VABI png_calloc_nid_postfix(png_const_structrp png_ptr, png_alloc_size_t size) {
    return png_calloc(png_ptr, size);
}

png_infop APS5_VABI png_create_info_struct_nid_postfix(png_const_structrp png_ptr) {
    return png_create_info_struct(png_ptr);
}

png_structp APS5_VABI png_create_read_struct_nid_postfix(png_const_charp user_png_ver, png_voidp error_ptr, png_error_ptr error_fn, png_error_ptr warn_fn) {
    return png_create_read_struct(user_png_ver, error_ptr, error_fn, warn_fn);
}

png_structp APS5_VABI png_create_read_struct_2_nid_postfix(png_const_charp user_png_ver, png_voidp error_ptr, png_error_ptr error_fn, png_error_ptr warn_fn, png_voidp mem_ptr, png_malloc_ptr malloc_fn, png_free_ptr free_fn) {
    return png_create_read_struct_2(user_png_ver, error_ptr, error_fn, warn_fn, mem_ptr, malloc_fn, free_fn);
}

png_structp APS5_VABI png_create_write_struct_nid_postfix(png_const_charp user_png_ver, png_voidp error_ptr, png_error_ptr error_fn, png_error_ptr warn_fn) {
    return png_create_write_struct(user_png_ver, error_ptr, error_fn, warn_fn);
}

png_structp APS5_VABI png_create_write_struct_2_nid_postfix(png_const_charp user_png_ver, png_voidp error_ptr, png_error_ptr error_fn, png_error_ptr warn_fn, png_voidp mem_ptr, png_malloc_ptr malloc_fn, png_free_ptr free_fn) {
    return png_create_write_struct_2(user_png_ver, error_ptr, error_fn, warn_fn, mem_ptr, malloc_fn, free_fn);
}

void APS5_VABI png_data_freer_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, int freer, png_uint_32 mask) {
    png_data_freer(png_ptr, info_ptr, freer, mask);
}

void APS5_VABI png_destroy_info_struct_nid_postfix(png_const_structrp png_ptr, png_infopp info_ptr_ptr) {
    png_destroy_info_struct(png_ptr, info_ptr_ptr);
}

void APS5_VABI png_destroy_read_struct_nid_postfix(png_structpp png_ptr_ptr, png_infopp info_ptr_ptr, png_infopp end_info_ptr_ptr) {
    png_destroy_read_struct(png_ptr_ptr, info_ptr_ptr, end_info_ptr_ptr);
}

void APS5_VABI png_destroy_write_struct_nid_postfix(png_structpp png_ptr_ptr, png_infopp info_ptr_ptr) {
    png_destroy_write_struct(png_ptr_ptr, info_ptr_ptr);
}

void APS5_VABI png_free_nid_postfix(png_const_structrp png_ptr, png_voidp ptr) {
    png_free(png_ptr, ptr);
}

void APS5_VABI png_free_data_nid_postfix(png_const_structrp png_ptr, png_inforp info_ptr, png_uint_32 free_me, int num) {
    png_free_data(png_ptr, info_ptr, free_me, num);
}

void APS5_VABI png_free_default_nid_postfix(png_const_structrp png_ptr, png_voidp ptr) {
    png_free_default(png_ptr, ptr);
}

png_alloc_size_t APS5_VABI png_get_chunk_malloc_max_nid_postfix(png_const_structrp png_ptr) {
    return png_get_chunk_malloc_max(png_ptr);
}

png_voidp APS5_VABI png_get_mem_ptr_nid_postfix(png_const_structrp png_ptr) {
    return png_get_mem_ptr(png_ptr);
}

png_voidp APS5_VABI png_malloc_nid_postfix(png_const_structrp png_ptr, png_alloc_size_t size) {
    return png_malloc(png_ptr, size);
}

png_voidp APS5_VABI png_malloc_default_nid_postfix(png_const_structrp png_ptr, png_alloc_size_t size) {
    return png_malloc_default(png_ptr, size);
}

png_voidp APS5_VABI png_malloc_warn_nid_postfix(png_const_structrp png_ptr, png_alloc_size_t size) {
    return png_malloc_warn(png_ptr, size);
}

void APS5_VABI png_set_chunk_malloc_max_nid_postfix(png_structrp png_ptr, png_alloc_size_t user_chunk_cache_max) {
    png_set_chunk_malloc_max(png_ptr, user_chunk_cache_max);
}

void APS5_VABI png_set_compression_mem_level_nid_postfix(png_structrp png_ptr, int mem_level) {
    png_set_compression_mem_level(png_ptr, mem_level);
}

void APS5_VABI png_set_mem_fn_nid_postfix(png_structrp png_ptr, png_voidp mem_ptr, png_malloc_ptr malloc_fn, png_free_ptr free_fn) {
    png_set_mem_fn(png_ptr, mem_ptr, malloc_fn, free_fn);
}

void APS5_VABI png_set_text_compression_mem_level_nid_postfix(png_structrp png_ptr, int mem_level) {
    png_set_text_compression_mem_level(png_ptr, mem_level);
}

}
