#include "prx/libSceNKWebKit/src/Object.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

namespace NKWebKit {

Object::Object() {
    _ZN3WTF20initializeMainThreadEv();
}

std::uint32_t TypeID(ObjectType type) {
    using enum ObjectType;
    if (type == OpenPanelResultListener) type = FramePolicyListener;
    if (type == CookieManager) return ProgramWebKitVersion() == WebKitVersion::V610 ? TypeID(ContextMenuListener) + 1 : 0;
    const auto number = static_cast<std::uint32_t>(type);
    switch (ProgramWebKitVersion()) {
        case WebKitVersion::V610: {
            constexpr std::uint32_t numberOfBundlePageGroup = 125;
            if (type == BundlePageGroup) return numberOfBundlePageGroup;
            if (type == InspectorConfiguration || type == SpeechRecognitionPermissionCallback || type == MediaKeySystemPermissionCallback) return 0;
            const std::uint32_t added = (type >= PageHandle) + (type >= ProtectionSpace) + (type >= CustomHeaderFields) + (type >= BundlePageOverlay);
            const std::uint32_t missing = (type > InspectorConfiguration) + (type > SpeechRecognitionPermissionCallback) + (type > MediaKeySystemPermissionCallback);
            return number + added - missing;
        }
        case WebKitVersion::V616:
            if (type == BundleNavigationAction) return 0;
            return number + (type >= Bundle) - (type > BundleNavigationAction);
        default:
            return number;
    }
}

}  // namespace NKWebKit

extern "C" {
std::uint32_t APS5_VABI WKGetTypeID(const void* object) {
    return NKWebKit::TypeID(NKWebKit::ToObject(object, __func__)->Type());
}

const void* APS5_VABI WKRetain(const void* object) {
    NKWebKit::ToObject(object, __func__)->Ref();
    return object;
}

void APS5_VABI WKRelease(const void* object) {
    NKWebKit::ToObject(object, __func__)->Deref();
}
}
