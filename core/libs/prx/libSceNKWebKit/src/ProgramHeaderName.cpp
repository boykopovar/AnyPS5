#include "prx/libSceNKWebKit/src/ProgramHeaderName.hpp"

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <array>
#include <cstddef>

namespace {

using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;
using NKWebKit::HttpAbi::headerNames;
using NKWebKit::HttpAbi::HTTPHeaderName;

constexpr int NotInList = -1;

constexpr WebKitVersion FirstVersionWith(HTTPHeaderName name) {
    switch (name) {
        case HTTPHeaderName::ClearSiteData:
        case HTTPHeaderName::ReportingEndpoints:
        case HTTPHeaderName::SecFetchDest:
        case HTTPHeaderName::SecFetchMode:
        case HTTPHeaderName::SecFetchSite:
            return WebKitVersion::V616;
        case HTTPHeaderName::CrossOriginEmbedderPolicy:
        case HTTPHeaderName::CrossOriginEmbedderPolicyReportOnly:
        case HTTPHeaderName::CrossOriginOpenerPolicy:
        case HTTPHeaderName::CrossOriginOpenerPolicyReportOnly:
        case HTTPHeaderName::ReportTo:
        case HTTPHeaderName::ServiceWorkerNavigationPreload:
            return WebKitVersion::V613;
        default:
            return WebKitVersion::V610;
    }
}

struct HeaderList {
    std::array<int, headerNames.size()> numbers;
    std::array<HTTPHeaderName, headerNames.size()> names;
    int size;
};

consteval HeaderList HeadersOf(WebKitVersion version) {
    HeaderList list{};
    for (std::size_t index = 0; index < headerNames.size(); ++index) {
        const auto name = static_cast<HTTPHeaderName>(index);
        if (FirstVersionWith(name) > version) {
            list.numbers[index] = NotInList;
            continue;
        }
        list.names[list.size] = name;
        list.numbers[index] = list.size++;
    }
    return list;
}

constexpr std::array headerLists{HeadersOf(WebKitVersion::V610), HeadersOf(WebKitVersion::V613), HeadersOf(WebKitVersion::V616)};

static_assert(headerLists[0].size == 84);
static_assert(headerLists[1].size == 90);
static_assert(headerLists[2].size == 95);

const HeaderList& ProgramHeaders() {
    return headerLists[static_cast<std::size_t>(ProgramWebKitVersion())];
}

}  // namespace

int NKWebKit::HttpAbi::HeaderNumberInProgram_nid_no_patch(HTTPHeaderName name) {
    const auto index = static_cast<std::size_t>(name);
    return index < headerNames.size() ? ProgramHeaders().numbers[index] : NotInList;
}

std::optional<HTTPHeaderName> NKWebKit::HttpAbi::HeaderNameInProgram_nid_no_patch(int number) {
    const auto& headers = ProgramHeaders();
    if (number < 0 || number >= headers.size) return std::nullopt;
    return headers.names[number];
}
