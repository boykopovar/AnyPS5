#pragma once

#include <stddef.h>
#include <stdio.h>

#undef fclose
#undef ferror
#undef fflush
#undef fopen
#undef fread
#undef fwrite
#undef remove

int Aps5PngClose_nid_no_patch(FILE* stream);
int Aps5PngError_nid_no_patch(FILE* stream);
int Aps5PngFlush_nid_no_patch(FILE* stream);
FILE* Aps5PngOpen_nid_no_patch(const char* path, const char* mode);
size_t Aps5PngRead_nid_no_patch(void* buffer, size_t size, size_t count, FILE* stream);
size_t Aps5PngWrite_nid_no_patch(const void* buffer, size_t size, size_t count, FILE* stream);
int Aps5PngRemove_nid_no_patch(const char* path);

#define fclose Aps5PngClose_nid_no_patch
#define ferror Aps5PngError_nid_no_patch
#define fflush Aps5PngFlush_nid_no_patch
#define fopen Aps5PngOpen_nid_no_patch
#define fread Aps5PngRead_nid_no_patch
#define fwrite Aps5PngWrite_nid_no_patch
#define remove Aps5PngRemove_nid_no_patch
