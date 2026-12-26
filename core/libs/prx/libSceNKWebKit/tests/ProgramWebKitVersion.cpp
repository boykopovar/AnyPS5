#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::WebKitVersion;

std::array<std::byte, 0x60> processParameters{};

}  // namespace

int main() {
    if (!ProcessParametersFixture::Install(processParameters.data(), processParameters.size())) return 1;
    constexpr std::pair<std::uint32_t, WebKitVersion> programs[] = {
        {0, WebKitVersion::V613},
        {1, WebKitVersion::V610},
        {0x03200001, WebKitVersion::V610},
        {0x05ffffff, WebKitVersion::V610},
        {0x06000000, WebKitVersion::V613},
        {0x08ffffff, WebKitVersion::V613},
        {0x09000000, WebKitVersion::V616},
        {0x13400000, WebKitVersion::V616},
        {0xffffffff, WebKitVersion::V616},
    };
    for (const auto& [sdkVersion, expected] : programs) {
        std::memcpy(processParameters.data() + 0x14, &sdkVersion, sizeof(sdkVersion));
        const auto version = NKWebKit::ProgramWebKitVersion();
        const auto layout = NKWebKit::WithProgramLayout<char, short, int>([]<typename Layout>(std::type_identity<Layout>) { return sizeof(Layout); });
        if (version == expected && layout == std::size_t{1} << static_cast<int>(expected)) continue;
        std::fprintf(stderr, "SDK version %08x: version %d, layout of %zu bytes\n", sdkVersion, static_cast<int>(version), layout);
        return 1;
    }
    return 0;
}
