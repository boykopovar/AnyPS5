# libSceNKWebKit

## add Unknown function info

- [WTF::FunctionDispatcher](../../../core/libs/prx/libSceNKWebKit/src/FunctionDispatcher.cpp) (libSceNKWebKit) - not compared with a console module. The 8-byte vtable-pointer-only layout follows [FunctionDispatcher.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/FunctionDispatcher.h#L36-L44) and the constructor/destructor bodies follow [FunctionDispatcher.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/FunctionDispatcher.cpp#L30-L36). The vtable's type-info slot is null, so guest RTTI on this class is unsupported, and calling the pure virtual `dispatch` slot throws `std::logic_error`. The deleting destructor frees through the guest global `operator delete`, since the class is not fast-allocated. Closes when: compared with a console module.

## remove `_ZN3WTF18FunctionDispatcherC2Ev`

## remove `_ZN3WTF18FunctionDispatcherD0Ev`
