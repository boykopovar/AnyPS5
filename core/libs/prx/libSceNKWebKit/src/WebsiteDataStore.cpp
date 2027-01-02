#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"

namespace NKWebKit {

const Retained<Object>& DefaultWebsiteDataStore() {
    static const auto& store = *new const Retained<Object>(Make<WebsiteDataStore>());
    return store;
}

}  // namespace NKWebKit

extern "C" {

const void* APS5_VABI WKWebsiteDataStoreGetDefaultDataStore() {
    return NKWebKit::DefaultWebsiteDataStore().Get();
}

}
