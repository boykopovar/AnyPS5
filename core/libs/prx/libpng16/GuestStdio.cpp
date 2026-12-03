#include "prx/libc/include/Api.hpp"
#include <cstddef>
#include <cstdio>

namespace {

FileStream* Guest(std::FILE* stream) {
    return reinterpret_cast<FileStream*>(stream);
}

}

extern "C" {

int Aps5PngClose_nid_no_patch(std::FILE* stream) {
    return fclose_nid_postfix(Guest(stream));
}

int Aps5PngError_nid_no_patch(std::FILE* stream) {
    return ferror_nid_postfix(Guest(stream));
}

int Aps5PngFlush_nid_no_patch(std::FILE* stream) {
    return fflush_nid_postfix(Guest(stream));
}

std::FILE* Aps5PngOpen_nid_no_patch(const char* path, const char* mode) {
    return reinterpret_cast<std::FILE*>(fopen_nid_postfix(path, mode));
}

std::size_t Aps5PngRead_nid_no_patch(void* buffer, std::size_t size, std::size_t count, std::FILE* stream) {
    return fread_nid_postfix(buffer, size, count, Guest(stream));
}

std::size_t Aps5PngWrite_nid_no_patch(const void* buffer, std::size_t size, std::size_t count, std::FILE* stream) {
    return fwrite_nid_postfix(buffer, size, count, Guest(stream));
}

int Aps5PngRemove_nid_no_patch(const char* path) {
    return remove_nid_postfix(path);
}

}
