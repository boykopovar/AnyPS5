#include "prx/libSceNKWebKit/include/AccessibilityObjectExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"

#include <atomic>

namespace {

std::atomic<bool> enhancedAccessibilityEnabled{false};

}  // namespace

extern "C" {

bool APS5_VABI WKAccessibilityEnhancedAccessibilityEnabled() {
    return enhancedAccessibilityEnabled.load(std::memory_order_relaxed);
}

void APS5_VABI _ZN7WebCore13AXObjectCache37setEnhancedUserInterfaceAccessibilityEb(bool enabled) {
    enhancedAccessibilityEnabled.store(enabled, std::memory_order_relaxed);
}

}
