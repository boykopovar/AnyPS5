#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <exception>

namespace {

FileStream* Guest(std::FILE* stream) {
    return reinterpret_cast<FileStream*>(stream);
}

template<typename TResult, typename TCall>
TResult Contain(TResult failure, TCall call) noexcept {
    try {
        return call();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "libpng16 guest stream: %s\n", error.what());
        errno = EIO;
        return failure;
    }
}

}

extern "C" {

int Aps5PngClose_nid_no_patch(std::FILE* stream) {
    return Contain(EOF, [&] { return fclose_nid_postfix(Guest(stream)); });
}

int Aps5PngError_nid_no_patch(std::FILE* stream) {
    return Contain(1, [&] { return ferror_nid_postfix(Guest(stream)); });
}

int Aps5PngFlush_nid_no_patch(std::FILE* stream) {
    return Contain(EOF, [&] { return fflush_nid_postfix(Guest(stream)); });
}

std::FILE* Aps5PngOpen_nid_no_patch(const char* path, const char* mode) {
    return Contain(static_cast<std::FILE*>(nullptr), [&] { return reinterpret_cast<std::FILE*>(fopen_nid_postfix(path, mode)); });
}

std::size_t Aps5PngRead_nid_no_patch(void* buffer, std::size_t size, std::size_t count, std::FILE* stream) {
    return Contain(std::size_t{0}, [&] { return fread_nid_postfix(buffer, size, count, Guest(stream)); });
}

std::size_t Aps5PngWrite_nid_no_patch(const void* buffer, std::size_t size, std::size_t count, std::FILE* stream) {
    return Contain(std::size_t{0}, [&] { return fwrite_nid_postfix(buffer, size, count, Guest(stream)); });
}

int Aps5PngRemove_nid_no_patch(const char* path) {
    return Contain(-1, [&] { return remove_nid_postfix(path); });
}

}
