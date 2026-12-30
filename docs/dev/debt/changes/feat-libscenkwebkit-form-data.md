# libSceNKWebKit

## add Functional

- [WebCore::FormData](../../../core/libs/prx/libSceNKWebKit/src/FormData.cpp) (libSceNKWebKit) - not compared with a console module. `lengthInBytes` throws for a file range to the end of the file and for blobs; `prepareForUpload`, `resolveBlobReferences` and `asSharedBuffer` throw `NotImplemented_nid_no_patch`. `FormDataAbi.hpp` has 72 bytes after [11.x](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/FormData.h#L205-L210) and below 6.00 80 bytes after [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/FormData.h#L267-L273), whose `Optional` keeps the flag before the value. The `std::variant` index is 4 bytes, as in libc++ ABI v1; the low byte is read and `0xFF` (valueless) throws. Objects come from `WTF::fastMalloc`, as `StaticNodeList` does in the 11.00 module. Closes when: compared with a console module or the firmware's allocation size.

## remove `_ZN7WebCore8FormData10appendBlobERKN3WTF3URLE`

## remove `_ZN7WebCore8FormData10appendDataEPKvm`

## remove `_ZN7WebCore8FormData6createEPKvm`

## remove `_ZN7WebCore8FormData6createEv`

## remove `_ZN7WebCore8FormDataD1Ev`

## remove `_ZN7WebCore8FormDataD2Ev`

## remove `_ZNK7WebCore8FormData12isolatedCopyEv`

## remove `_ZNK7WebCore8FormData7flattenEv`

## remove `_ZNK7WebCore8FormData9asBlobURLEv`

## remove `_ZNK7WebCore8FormData13lengthInBytesEv`
