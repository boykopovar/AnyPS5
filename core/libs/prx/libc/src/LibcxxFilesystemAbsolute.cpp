#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/LibcxxFilesystem.hpp"

#include <string>

extern "C" void* APS5_VABI _ZNSt3__14__fs10filesystem10__absoluteERKNS1_4pathEPNS_10error_codeE_nid_postfix(
    void* result, const void* path, void* error) {
    const LibcxxFilesystem::ErrorReporter reporter(__func__, "current_path", error);
    const auto relative = LibcxxFilesystem::ReadPath(path, __func__).text;
    if (!relative.empty() && relative.front() == '/') {
        LibcxxFilesystem::WritePath(result, relative, LibcxxFilesystem::RecommendCapacity(relative.size()), __func__);
        return result;
    }
    std::string joined;
    if (!LibcxxFilesystem::CurrentDirectory(joined)) {
        reporter.Report(*__error_nid_postfix(), "call to getcwd failed");
        LibcxxFilesystem::WritePath(result, std::string(), LibcxxFilesystem::RecommendCapacity(0), __func__);
        return result;
    }
    auto capacity = LibcxxFilesystem::RecommendCapacity(joined.size());
    if (!joined.empty() && joined.back() != '/') {
        if (joined.size() == capacity) capacity = LibcxxFilesystem::GrowCapacity(capacity, capacity + 1);
        joined.push_back('/');
    }
    if (capacity - joined.size() < relative.size()) capacity = LibcxxFilesystem::GrowCapacity(capacity, joined.size() + relative.size());
    joined += relative;
    LibcxxFilesystem::WritePath(result, joined, capacity, __func__);
    return result;
}
