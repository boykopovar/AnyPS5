#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "WKPage zoom check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireInvalidArgument(Function function) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

}

int main() {
    auto page = NKWebKit::Make<NKWebKit::Page>();
    const void* pageRef = NKWebKit::ToRef(page);

    Require(WKPageGetPageZoomFactor(pageRef) == 1.0);
    Require(WKPageGetTextZoomFactor(pageRef) == 1.0);
    Require(!WKPageSupportsTextZoom(pageRef));

    Require(WKPageGetScaleFactor(pageRef) == 1.0 && WKPageGetBackingScaleFactor(pageRef) == 1.0);
    WKPageSetCustomBackingScaleFactor(pageRef, 1.1);
    Require(WKPageGetBackingScaleFactor(pageRef) == static_cast<double>(1.1f));
    WKPageSetCustomBackingScaleFactor(pageRef, -1.0);
    Require(WKPageGetBackingScaleFactor(pageRef) == -1.0);
    WKPageSetCustomBackingScaleFactor(pageRef, 1e-50);
    Require(WKPageGetBackingScaleFactor(pageRef) == 1.0);
    WKPageSetCustomBackingScaleFactor(pageRef, 2.0);
    WKPageSetCustomBackingScaleFactor(pageRef, -0.0);
    Require(WKPageGetBackingScaleFactor(pageRef) == 1.0 && WKPageGetScaleFactor(pageRef) == 1.0);
    RequireInvalidArgument([] { WKPageGetScaleFactor(nullptr); });
    RequireInvalidArgument([] { WKPageGetBackingScaleFactor(nullptr); });
    RequireInvalidArgument([] { WKPageSetCustomBackingScaleFactor(nullptr, 2.0); });

    WKPageSetPageZoomFactor(pageRef, 1.5);
    Require(WKPageGetPageZoomFactor(pageRef) == 1.5);

    WKPageSetTextZoomFactor(pageRef, 2.0);
    Require(WKPageGetTextZoomFactor(pageRef) == 2.0);

    WKPageSetPageAndTextZoomFactors(pageRef, 1.25, 1.75);
    Require(WKPageGetPageZoomFactor(pageRef) == 1.25);
    Require(WKPageGetTextZoomFactor(pageRef) == 1.75);

    WKPageSetPageZoomFactor(pageRef, 0.0);
    Require(WKPageGetPageZoomFactor(pageRef) == 1.25);
    WKPageSetPageZoomFactor(pageRef, -0.0);
    Require(WKPageGetPageZoomFactor(pageRef) == 1.25);
    WKPageSetPageZoomFactor(pageRef, -0.5);
    Require(WKPageGetPageZoomFactor(pageRef) == 1.25);
    WKPageSetPageZoomFactor(pageRef, -std::numeric_limits<double>::infinity());
    Require(WKPageGetPageZoomFactor(pageRef) == 1.25);
    Require(WKPageGetTextZoomFactor(pageRef) == 1.75);

    WKPageSetTextZoomFactor(pageRef, 0.0);
    Require(WKPageGetTextZoomFactor(pageRef) == 0.0);
    WKPageSetTextZoomFactor(pageRef, -1.0);
    Require(WKPageGetTextZoomFactor(pageRef) == -1.0);
    Require(WKPageGetPageZoomFactor(pageRef) == 1.25);

    WKPageSetPageAndTextZoomFactors(pageRef, -1.0, 2.5);
    Require(WKPageGetPageZoomFactor(pageRef) == -1.0);
    Require(WKPageGetTextZoomFactor(pageRef) == 2.5);

    WKPageSetPageAndTextZoomFactors(pageRef, 2.5, 0.0);
    Require(WKPageGetPageZoomFactor(pageRef) == 2.5);
    Require(WKPageGetTextZoomFactor(pageRef) == 0.0);

    const double nanValue = std::numeric_limits<double>::quiet_NaN();
    const double infValue = std::numeric_limits<double>::infinity();

    WKPageSetPageZoomFactor(pageRef, nanValue);
    Require(std::isnan(WKPageGetPageZoomFactor(pageRef)));
    WKPageSetPageZoomFactor(pageRef, infValue);
    Require(WKPageGetPageZoomFactor(pageRef) == infValue);

    WKPageSetTextZoomFactor(pageRef, nanValue);
    Require(std::isnan(WKPageGetTextZoomFactor(pageRef)));
    WKPageSetTextZoomFactor(pageRef, infValue);
    Require(WKPageGetTextZoomFactor(pageRef) == infValue);

    WKPageSetPageAndTextZoomFactors(pageRef, nanValue, 2.5);
    Require(std::isnan(WKPageGetPageZoomFactor(pageRef)));
    Require(WKPageGetTextZoomFactor(pageRef) == 2.5);

    WKPageSetPageAndTextZoomFactors(pageRef, 2.5, -infValue);
    Require(WKPageGetPageZoomFactor(pageRef) == 2.5);
    Require(WKPageGetTextZoomFactor(pageRef) == -infValue);

    RequireInvalidArgument([] { WKPageGetPageZoomFactor(nullptr); });
    RequireInvalidArgument([] { WKPageGetTextZoomFactor(nullptr); });
    RequireInvalidArgument([] { WKPageSetPageZoomFactor(nullptr, 1.5); });
    RequireInvalidArgument([] { WKPageSetTextZoomFactor(nullptr, 1.5); });
    RequireInvalidArgument([] { WKPageSetPageAndTextZoomFactors(nullptr, 1.5, 1.5); });
    RequireInvalidArgument([] { WKPageSupportsTextZoom(nullptr); });

    auto bundlePage = NKWebKit::Make<NKWebKit::BundlePage>();
    const void* bundlePageRef = NKWebKit::ToRef(bundlePage);

    Require(WKBundlePageGetPageZoomFactor(bundlePageRef) == 1.0);
    Require(WKBundlePageGetTextZoomFactor(bundlePageRef) == 1.0);

    WKBundlePageSetPageZoomFactor(bundlePageRef, 1.5);
    Require(WKBundlePageGetPageZoomFactor(bundlePageRef) == 1.5);

    WKBundlePageSetTextZoomFactor(bundlePageRef, 2.0);
    Require(WKBundlePageGetTextZoomFactor(bundlePageRef) == 2.0);

    WKBundlePageSetPageZoomFactor(bundlePageRef, 0.0);
    Require(WKBundlePageGetPageZoomFactor(bundlePageRef) == 1.5);
    WKBundlePageSetPageZoomFactor(bundlePageRef, -0.5);
    Require(WKBundlePageGetPageZoomFactor(bundlePageRef) == 1.5);

    WKBundlePageSetTextZoomFactor(bundlePageRef, 0.0);
    Require(WKBundlePageGetTextZoomFactor(bundlePageRef) == 2.0);
    WKBundlePageSetTextZoomFactor(bundlePageRef, -1.0);
    Require(WKBundlePageGetTextZoomFactor(bundlePageRef) == 2.0);

    WKBundlePageSetPageZoomFactor(bundlePageRef, nanValue);
    Require(WKBundlePageGetPageZoomFactor(bundlePageRef) == 1.5);
    WKBundlePageSetPageZoomFactor(bundlePageRef, infValue);
    Require(WKBundlePageGetPageZoomFactor(bundlePageRef) == 1.5);

    WKBundlePageSetTextZoomFactor(bundlePageRef, nanValue);
    Require(WKBundlePageGetTextZoomFactor(bundlePageRef) == 2.0);
    WKBundlePageSetTextZoomFactor(bundlePageRef, infValue);
    Require(WKBundlePageGetTextZoomFactor(bundlePageRef) == 2.0);

    RequireInvalidArgument([] { WKBundlePageGetPageZoomFactor(nullptr); });
    RequireInvalidArgument([] { WKBundlePageGetTextZoomFactor(nullptr); });
    RequireInvalidArgument([] { WKBundlePageSetPageZoomFactor(nullptr, 1.5); });
    RequireInvalidArgument([] { WKBundlePageSetTextZoomFactor(nullptr, 1.5); });

    RequireInvalidArgument([&] { WKBundlePageGetPageZoomFactor(pageRef); });
    RequireInvalidArgument([&] { WKBundlePageGetTextZoomFactor(pageRef); });
    RequireInvalidArgument([&] { WKBundlePageSetPageZoomFactor(pageRef, 1.5); });
    RequireInvalidArgument([&] { WKBundlePageSetTextZoomFactor(pageRef, 1.5); });

    WKRelease(bundlePageRef);
    WKRelease(pageRef);
    return 0;
}
