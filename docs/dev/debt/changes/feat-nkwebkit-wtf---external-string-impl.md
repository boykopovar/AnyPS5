# libSceNKWebKit

## add Unknown function info

- [WTF::ExternalStringImpl](../../../core/libs/prx/libSceNKWebKit/src/ExternalStringImpl.cpp) (libSceNKWebKit) - console ABI and behavior are unmeasured. The 32-byte `ExternalStringImpl` layout (`StringImpl` base at 0, 8-byte `Function` callable wrapper pointer at 24), 8-byte non-trivial `Ref<ExternalStringImpl>` sret return and `BufferExternal` ownership bit (`3`) follow [ExternalStringImpl.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/ExternalStringImpl.h), [ExternalStringImpl.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/ExternalStringImpl.cpp) and [StringImpl.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/StringImpl.h), pinned with `static_assert`; `WtfAbi::Release` invokes the stored free callable with `(impl, data, sizeInBytes)` and its deleting destructor, while `StringImpl::destroy` remains stubbed. Null `Function` references, empty callable wrappers and null character pointers throw `std::invalid_argument`, and lengths past `0x7FFFFFFF` throw `std::length_error`, where upstream asserts or overflows. Closes when: compared with a console module.

## remove `_ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE`

## remove `_ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE`
