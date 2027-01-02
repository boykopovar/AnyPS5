#pragma once

#include "prx/libc/include/FilesystemForwards.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace LibcxxFilesystem {

enum class FileType : signed char {
    NotFound = -1,
    None = 0,
    Regular = 1,
    Directory = 2,
    Symlink = 3,
    Block = 4,
    Character = 5,
    Fifo = 6,
    Socket = 7,
    Unknown = 8,
};

struct Attributes {
    FileStat stat {};
    FileType type = FileType::None;
    int error = 0;
};

struct PathText {
    std::string text;
    std::uint64_t data;
};

std::uint64_t RecommendCapacity(std::uint64_t size);
std::uint64_t GrowCapacity(std::uint64_t capacity, std::uint64_t required);
PathText ReadPath(const void* path, const char* caller);
void ReleasePath(const void* path);
void WritePath(void* result, const std::string& text, std::uint64_t capacity, const char* caller);
bool CurrentDirectory(std::string& current);
std::size_t ParentLength(const std::string& path);

const FilesystemForwards_nid_no_patch& Kernel();
FileType TypeOfMode(std::uint16_t mode);
Attributes Inspect(const std::string& path);
Attributes InspectLink(const std::string& path);

class ErrorReporter {
public:
    ErrorReporter(const char* caller, const char* operation, void* error, const std::string* path1 = nullptr, const std::string* path2 = nullptr);
    void Report(int value, const char* detail = nullptr) const;

private:
    const char* caller;
    const char* operation;
    void* error;
    const std::string* path1;
    const std::string* path2;
};

}
