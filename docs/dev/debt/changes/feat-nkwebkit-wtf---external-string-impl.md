# libSceNKWebKit

## add Unknown function info

- [WTF::ExternalStringImpl](../../../core/libs/prx/libSceNKWebKit/src/ExternalStringImpl.cpp) (libSceNKWebKit) - console ABI and behavior are unverified, and `StringImpl::destroy` remains stubbed. Null `Function` references, empty wrappers and null character pointers throw `std::invalid_argument`; lengths past `0x7FFFFFFF` (8-bit) or `0x7FFFFFF3` (16-bit, keeping `sizeInBytes` within `unsigned`) throw `std::length_error` instead of asserting or overflowing. The 32-byte layout (`BufferExternal` bit 3), 24-byte free-callable vtable and 8-byte non-trivial `Ref` sret return follow [PS5-WebKit-11.x ExternalStringImpl](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/ExternalStringImpl.cpp) and its paired `ExternalStringImpl.h` and `StringImpl.h` (`static_assert`); `WtfAbi::Release` invokes the free callback and deleting destructor. Closes when: compared with a console module.

## remove `_ZN3WTF18ExternalStringImpl6createEPKDsjONS_8FunctionIFvPS0_PvjEEE`

## remove `_ZN3WTF18ExternalStringImpl6createEPKhjONS_8FunctionIFvPS0_PvjEEE`
