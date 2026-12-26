#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static std::size_t DispatchCacheEntries() { return Driver::dispatchCacheEntries(); }
};

}

namespace {

constexpr std::uint64_t DefaultBytes = std::uint64_t{1} << 30u;
constexpr std::size_t DefaultEntries = 262144;
constexpr const char* BytesName = "APS5_DISPATCH_CACHE_BYTES";
constexpr const char* EntriesName = "APS5_DISPATCH_CACHE_ENTRIES";
constexpr const char* StampName = "APS5_DISPATCH_STAMP_VALIDATE";

void Unset(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

std::uint64_t Number(const char* text, std::uint64_t fallback) {
    return text != nullptr && *text != '\0' ? std::strtoull(text, nullptr, 10) : fallback;
}

}

int main(int argc, char** argv) {
    const bool expect = argc == 4 && std::strcmp(argv[1], "expect") == 0;
    if (!expect && argc != 1) {
        std::fprintf(stderr, "usage: %s [expect bytes entries]\n", argv[0]);
        return 1;
    }
    if (!expect) {
        Unset(BytesName);
        Unset(EntriesName);
        Unset(StampName);
    }
    const auto expectedBytes = expect ? Number(argv[2], 0) : DefaultBytes;
    const auto bytes = AgcDriver::DriverDetail::Driver::DispatchCacheBytes();
    if (bytes != expectedBytes) {
        std::fprintf(stderr, "the dispatch cache is %llu bytes, not %llu\n",
                     static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(expectedBytes));
        return 1;
    }
    const auto expectedEntries = static_cast<std::size_t>(expect ? Number(argv[3], 0) : DefaultEntries);
    const auto entries = AgcDriver::DriverDetail::DriverTestAccess::DispatchCacheEntries();
    if (entries != expectedEntries) {
        std::fprintf(stderr, "the dispatch cache holds %zu entries, not %zu\n", entries, expectedEntries);
        return 1;
    }
    std::printf("dispatch cache defaults: %llu bytes, %zu entries\n",
                static_cast<unsigned long long>(bytes), entries);
    return 0;
}
