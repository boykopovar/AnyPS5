#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

extern "C" {

void APS5_VABI WKPageSetPageContextMenuClient(const void* pageRef, const void*) {
    if (pageRef && NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610) NKWebKit::MutablePage(pageRef, __func__);
}

}
