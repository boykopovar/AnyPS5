#include "prx/libpng16/include/Exports.hpp"

extern "C" {

int APS5_VABI png_image_begin_read_from_file_nid_postfix(png_imagep image, const char *file_name) {
    return png_image_begin_read_from_file(image, file_name);
}

int APS5_VABI png_image_begin_read_from_memory_nid_postfix(png_imagep image, png_const_voidp memory, size_t size) {
    return png_image_begin_read_from_memory(image, memory, size);
}

int APS5_VABI png_image_begin_read_from_stdio_nid_postfix(png_imagep image, FILE *file) {
    return png_image_begin_read_from_stdio(image, file);
}

int APS5_VABI png_image_finish_read_nid_postfix(png_imagep image, png_const_colorp background, void *buffer, png_int_32 row_stride, void *colormap) {
    return png_image_finish_read(image, background, buffer, row_stride, colormap);
}

void APS5_VABI png_image_free_nid_postfix(png_imagep image) {
    png_image_free(image);
}

int APS5_VABI png_image_write_to_file_nid_postfix(png_imagep image, const char *file, int convert_to_8bit, const void *buffer, png_int_32 row_stride, const void *colormap) {
    return png_image_write_to_file(image, file, convert_to_8bit, buffer, row_stride, colormap);
}

int APS5_VABI png_image_write_to_memory_nid_postfix(png_imagep image, void *memory, png_alloc_size_t *memory_bytes, int convert_to_8_bit, const void *buffer, png_int_32 row_stride, const void *colormap) {
    return png_image_write_to_memory(image, memory, memory_bytes, convert_to_8_bit, buffer, row_stride, colormap);
}

int APS5_VABI png_image_write_to_stdio_nid_postfix(png_imagep image, FILE *file, int convert_to_8_bit, const void *buffer, png_int_32 row_stride, const void *colormap) {
    return png_image_write_to_stdio(image, file, convert_to_8_bit, buffer, row_stride, colormap);
}

}
