#ifndef RELINKER_ANALYSIS_SDKSYSCALLROUTES_HPP
#define RELINKER_ANALYSIS_SDKSYSCALLROUTES_HPP

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace Relinker {

struct SdkSyscallRoute {
    std::uint32_t Number;
    std::string_view Export;
    std::string_view Nid;
};

inline constexpr std::array<SdkSyscallRoute, 4> SdkSyscallRoutes{{
    {9, "link", "Pd7KtJ1gybk"},
    {57, "symlink", "waIF+5fE5HQ"},
    {58, "readlink", "pd02UI9TbOA"},
    {191, "pathconf", "oc98+zOImus"},
}};

inline constexpr std::string_view SdkSyscallRouteLibrary = "libkernel_sys.prx";

inline const SdkSyscallRoute* FindSdkSyscallRoute(const std::uint32_t number) {
    const auto route = std::find_if(SdkSyscallRoutes.begin(), SdkSyscallRoutes.end(), [&](const SdkSyscallRoute& candidate) { return candidate.Number == number; });
    return route == SdkSyscallRoutes.end() ? nullptr : &*route;
}

}

#endif
