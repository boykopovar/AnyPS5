#include "prx/libpng16/include/Exports.hpp"
#include <png.h>

extern "C" {

void APS5_VABI png_benign_error_nid_postfix(png_const_structp png_ptr, png_const_charp warning_message) {
    png_benign_error(png_ptr, warning_message);
}

void APS5_VABI png_chunk_benign_error_nid_postfix(png_const_structp png_ptr, png_const_charp warning_message) {
    png_chunk_benign_error(png_ptr, warning_message);
}

void APS5_VABI png_chunk_error_nid_postfix(png_const_structp png_ptr, png_const_charp error_message) {
    png_chunk_error(png_ptr, error_message);
}

void APS5_VABI png_chunk_warning_nid_postfix(png_const_structp png_ptr, png_const_charp warning_message) {
    png_chunk_warning(png_ptr, warning_message);
}

void APS5_VABI png_error_nid_postfix(png_const_structp png_ptr, png_const_charp error_message) {
    png_error(png_ptr, error_message);
}

png_voidp APS5_VABI png_get_error_ptr_nid_postfix(png_const_structp png_ptr) {
    return png_get_error_ptr(png_ptr);
}

void APS5_VABI png_longjmp_nid_postfix(png_const_structp png_ptr, int val) {
    png_longjmp(png_ptr, val);
}

void APS5_VABI png_set_benign_errors_nid_postfix(png_structp png_ptr, int allowed) {
    png_set_benign_errors(png_ptr, allowed);
}

void APS5_VABI png_set_error_fn_nid_postfix(png_structp png_ptr, png_voidp error_ptr, png_error_ptr error_fn, png_error_ptr warning_fn) {
    png_set_error_fn(png_ptr, error_ptr, error_fn, warning_fn);
}

void APS5_VABI png_warning_nid_postfix(png_const_structp png_ptr, png_const_charp warning_message) {
    png_warning(png_ptr, warning_message);
}

}
