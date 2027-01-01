#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>

struct GuestPngImage;

extern "C" {

typedef std::size_t png_alloc_size_t;
typedef unsigned char png_byte;
typedef unsigned short png_uint_16;
typedef unsigned int png_uint_32;
typedef int png_int_32;
typedef png_int_32 png_fixed_point;

typedef struct png_struct_def png_struct;
typedef struct png_info_def png_info;
typedef struct png_color_struct png_color;
typedef struct png_color_8_struct png_color_8;
typedef struct png_color_16_struct png_color_16;
typedef struct png_row_info_struct png_row_info;
typedef struct png_sPLT_struct png_sPLT_t;
typedef struct png_text_struct png_text;
typedef struct png_time_struct png_time;
typedef struct png_unknown_chunk_t png_unknown_chunk;

typedef png_byte* png_bytep;
typedef png_byte** png_bytepp;
typedef const png_byte* png_const_bytep;
typedef char* png_charp;
typedef char** png_charpp;
typedef const char* png_const_charp;
typedef void* png_voidp;
typedef const void* png_const_voidp;
typedef png_uint_16* png_uint_16p;
typedef const png_uint_16* png_const_uint_16p;
typedef const double* png_const_doublep;
typedef const png_fixed_point* png_const_fixed_point_p;

typedef png_struct* png_structp;
typedef png_struct** png_structpp;
typedef const png_struct* png_const_structp;
typedef png_info* png_infop;
typedef png_info** png_infopp;
typedef const png_info* png_const_infop;

typedef png_color* png_colorp;
typedef const png_color* png_const_colorp;
typedef png_color_8* png_color_8p;
typedef const png_color_8* png_const_color_8p;
typedef png_color_16* png_color_16p;
typedef const png_color_16* png_const_color_16p;
typedef png_row_info* png_row_infop;
typedef png_sPLT_t** png_sPLT_tpp;
typedef const png_sPLT_t* png_const_sPLT_tp;
typedef png_text* png_textp;
typedef const png_text* png_const_textp;
typedef png_time* png_timep;
typedef const png_time* png_const_timep;
typedef png_unknown_chunk* png_unknown_chunkp;
typedef png_unknown_chunk** png_unknown_chunkpp;
typedef const png_unknown_chunk* png_const_unknown_chunkp;

typedef void (APS5_VABI* png_error_ptr)(png_structp, png_const_charp);
typedef void (APS5_VABI* png_rw_ptr)(png_structp, png_bytep, std::size_t);
typedef void (APS5_VABI* png_flush_ptr)(png_structp);
typedef void (APS5_VABI* png_read_status_ptr)(png_structp, png_uint_32, int);
typedef void (APS5_VABI* png_write_status_ptr)(png_structp, png_uint_32, int);
typedef void (APS5_VABI* png_progressive_info_ptr)(png_structp, png_infop);
typedef void (APS5_VABI* png_progressive_end_ptr)(png_structp, png_infop);
typedef void (APS5_VABI* png_progressive_row_ptr)(png_structp, png_bytep, png_uint_32, int);
typedef void (APS5_VABI* png_user_transform_ptr)(png_structp, png_row_infop, png_bytep);
typedef int (APS5_VABI* png_user_chunk_ptr)(png_structp, png_unknown_chunkp);
typedef png_voidp (APS5_VABI* png_malloc_ptr)(png_structp, png_alloc_size_t);
typedef void (APS5_VABI* png_free_ptr)(png_structp, png_voidp);

}
