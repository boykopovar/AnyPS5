#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/LibcxxFilesystem.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace {

constexpr char Separator[] = "/";
constexpr char Empty[] = "";

LibcxxStringView Part(const LibcxxFilesystem::PathText& path, std::size_t offset, std::size_t size) {
    return {reinterpret_cast<const char*>(static_cast<std::uintptr_t>(path.data + offset)), size};
}

bool RootOnly(const std::string& text) {
    return text.find_first_not_of('/') == std::string::npos;
}

LibcxxStringView Filename(const LibcxxFilesystem::PathText& path) {
    const auto& text = path.text;
    if (RootOnly(text)) return {};
    if (text.back() == '/') return {Empty, 0};
    const auto separator = text.find_last_of('/');
    const auto start = separator == std::string::npos ? 0 : separator + 1;
    return Part(path, start, text.size() - start);
}

}

namespace LibcxxFilesystem {

std::size_t ParentLength(const std::string& path) {
    if (RootOnly(path)) return path.size();
    const auto last = path.find_last_not_of('/');
    if (last + 1 != path.size()) return last + 1;
    const auto separator = path.find_last_of('/');
    if (separator == std::string::npos) return 0;
    const auto parent = path.find_last_not_of('/', separator);
    return parent == std::string::npos ? separator + 1 : parent + 1;
}

}

extern "C" {

LibcxxStringView APS5_VABI _ZNKSt3__14__fs10filesystem4path16__root_directoryEv_nid_postfix(const void* self) {
    const auto path = LibcxxFilesystem::ReadPath(self, __func__);
    if (path.text.empty() || path.text.front() != '/') return {};
    return {Separator, 1};
}

LibcxxStringView APS5_VABI _ZNKSt3__14__fs10filesystem4path10__filenameEv_nid_postfix(const void* self) {
    return Filename(LibcxxFilesystem::ReadPath(self, __func__));
}

LibcxxStringView APS5_VABI _ZNKSt3__14__fs10filesystem4path11__extensionEv_nid_postfix(const void* self) {
    const auto path = LibcxxFilesystem::ReadPath(self, __func__);
    const auto name = Filename(path);
    const auto text = path.text.substr(path.text.size() - name.size);
    if (text.empty() || text == "." || text == "..") return {Empty, 0};
    const auto dot = text.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return {};
    return {name.data + dot, name.size - dot};
}

LibcxxStringView APS5_VABI _ZNKSt3__14__fs10filesystem4path13__parent_pathEv_nid_postfix(const void* self) {
    const auto path = LibcxxFilesystem::ReadPath(self, __func__);
    const auto size = LibcxxFilesystem::ParentLength(path.text);
    if (size == 0) return {};
    return Part(path, 0, size);
}

}
