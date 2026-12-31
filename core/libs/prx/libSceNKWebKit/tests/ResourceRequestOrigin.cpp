#include "prx/libSceNKWebKit/include/HttpHeaderMapExports.hpp"
#include "prx/libSceNKWebKit/include/ResourceRequestExports.hpp"
#include "prx/libSceNKWebKit/tests/ResourceRequestPrograms.hpp"

#include <cstdlib>
#include <cstring>

using NKWebKit::HttpAbi::CommonHeader;
using NKWebKit::HttpAbi::HTTPHeaderMap;
using NKWebKit::HttpAbi::HTTPHeaderName;
using ResourceRequestPrograms::ForEachRequestLayout;

static void Require(bool value) {
    if (!value) std::abort();
}

static HTTPHeaderMap& Headers(auto& request) {
    return *reinterpret_cast<HTTPHeaderMap*>(&request.httpHeaderFields);
}

template<typename Request>
static void TestRemovalAndInvalidation() {
    Request request{};
    request.resourceRequestUpdated = true;
    request.platformRequestUpdated = true;
    CommonHeader entries[] {
        {HTTPHeaderName::Origin, NKWebKit::WtfAbi::String{}},
        {HTTPHeaderName::Accept, NKWebKit::WtfAbi::String{}},
    };
    Headers(request) = {{entries, 2, 2}, {nullptr, 0, 0}};

    _ZN7WebCore19ResourceRequestBase15clearHTTPOriginEv(&request);

    Require(!request.platformRequestUpdated);
    Require(!_ZNK7WebCore13HTTPHeaderMap8containsENS_14HTTPHeaderNameE(&Headers(request), HTTPHeaderName::Origin));
    Require(_ZNK7WebCore13HTTPHeaderMap8containsENS_14HTTPHeaderNameE(&Headers(request), HTTPHeaderName::Accept));
}

template<typename Request>
static void TestInvalidationWithoutOrigin() {
    Request request{};
    request.resourceRequestUpdated = true;
    request.platformRequestUpdated = true;
    CommonHeader entry{HTTPHeaderName::Accept, NKWebKit::WtfAbi::String{}};
    Headers(request) = {{&entry, 1, 1}, {nullptr, 0, 0}};

    _ZN7WebCore19ResourceRequestBase15clearHTTPOriginEv(&request);

    Require(!request.platformRequestUpdated);
    Require(_ZNK7WebCore13HTTPHeaderMap8containsENS_14HTTPHeaderNameE(&Headers(request), HTTPHeaderName::Accept));
}

int main() {
    ForEachRequestLayout([]<typename Request>() {
        TestRemovalAndInvalidation<Request>();
        TestInvalidationWithoutOrigin<Request>();
    });
    return 0;
}
