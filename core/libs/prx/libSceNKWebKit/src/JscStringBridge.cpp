#include "prx/libSceJsc/include/WtfStringCreateExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

namespace NKWebKit {

namespace {

void DestroyString(Jsc::WtfAbi::StringImpl* string) {
    _ZN3WTF10StringImpl7destroyEPS0_(reinterpret_cast<WtfAbi::StringImpl*>(string));
}

struct StringDestroyRegistration {
    StringDestroyRegistration() {
        RegisterStringDestroy_nid_no_patch(&DestroyString);
    }

    ~StringDestroyRegistration() {
        RegisterStringDestroy_nid_no_patch(nullptr);
    }
};

const StringDestroyRegistration stringDestroyRegistration{};

}

}
