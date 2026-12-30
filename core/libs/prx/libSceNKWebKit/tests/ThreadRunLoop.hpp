#pragma once

#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"

namespace NKWebKit::Tests {

inline void APS5_VABI DeleteStop(WtfAbi::VoidCallableWrapper* self) {
    delete self;
}

inline void APS5_VABI CallStop(WtfAbi::VoidCallableWrapper*) {
    _ZN3WTF7RunLoop4stopEv(_ZN3WTF7RunLoop7currentEv());
}

inline void RunLoopOfThisThread() {
    static const WtfAbi::VoidCallableWrapperVtable vtable{nullptr, DeleteStop, CallStop};
    WtfAbi::VoidFunction stop{new WtfAbi::VoidCallableWrapper{&vtable}};
    _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(_ZN3WTF7RunLoop7currentEv(), &stop);
    WKRunLoopRunMain();
}

}  // namespace NKWebKit::Tests
