#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace LibcxxFilesystem {

struct PathText {
    std::string text;
    std::uint64_t data;
};

std::uint64_t RecommendCapacity(std::uint64_t size);
std::uint64_t GrowCapacity(std::uint64_t capacity, std::uint64_t required);
PathText ReadPath(const void* path, const char* caller);
void WritePath(void* result, const std::string& text, std::uint64_t capacity, const char* caller);
bool CurrentDirectory(std::string& current);
std::size_t ParentLength(const std::string& path);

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
