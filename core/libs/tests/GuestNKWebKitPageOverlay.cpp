#include "prx/libSceNKWebKit/include/BundlePageOverlayExports.hpp"
#include <cstdio>

int main() {
    using FractionFadedIn = float (APS5_VABI*)(const void*);
    const auto fraction = reinterpret_cast<FractionFadedIn>(&WKBundlePageOverlayFractionFadedIn);
    const int overlay = 0;
    if (fraction(nullptr) != 1.0f || fraction(&overlay) != 1.0f) {
        std::fputs("failed: overlay fade fraction\n", stderr);
        return 1;
    }
    return 0;
}
