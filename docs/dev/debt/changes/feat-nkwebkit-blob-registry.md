# libSceNKWebKit

## add Functional

- [WebCore::BlobRegistryImpl](../../../core/libs/prx/libSceNKWebKit/src/BlobRegistry.cpp) (libSceNKWebKit) - compared with builds of WebKit 610 and 613.1.17, not with a console module. Programs below 6.00 get the layout of [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/BlobRegistryImpl.h), later ones that of [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobRegistryImpl.h); from 9.00 every member throws `NotImplemented_nid_no_patch`. Closes when: the layout of 616 is served and the registry is compared with a console module.
- [Files in a WebCore::BlobRegistryImpl](../../../core/libs/prx/libSceNKWebKit/src/BlobRegistry.cpp) (libSceNKWebKit) - the registry reads, slices and writes file items, but no export here makes one: `registerFileBlobURL`, `registerBlobURLOptionallyFileBacked`, `filesInBlob` and `writeBlobsToTemporaryFiles` throw `NotImplemented_nid_no_patch`. As in the [source](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/BlobRegistryImpl.cpp), `writeBlobToFilePath` writes whole files and whole buffers and ignores the offset and the length of a slice. Closes when: those four functions are implemented.
- [Loading blob addresses](../../../core/libs/prx/libSceNKWebKit/src/BlobRegistry.cpp) (libSceNKWebKit) - in the source `registerBlobURL` with parts also registers a loader for the `blob` scheme, and `createResourceHandle` makes one; here nothing loads such an address and `createResourceHandle` throws `NotImplemented_nid_no_patch`. Closes when: `ResourceHandle` exists.
- [WebCore::SharedBuffer::data](../../../core/libs/prx/libSceNKWebKit/src/SharedBuffer.cpp) (libSceNKWebKit) - throws `NotImplemented_nid_no_patch` for a program below 6.00, whose layout differs. The layout follows [SharedBuffer.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/SharedBuffer.h); segments of bytes are compared with builds of WebKit 613.1.17 and 616, a mapped file and a provider only with the source, none with a console module. Closes when: the older layout is served and the segments are compared with a console module.

## remove `_ZN7WebCore12blobRegistryEv`

## remove `_ZN7WebCore16BlobRegistryImplC1Ev`

## remove `_ZN7WebCore16BlobRegistryImplC2Ev`

## remove `_ZN7WebCore16BlobRegistryImplC1ERKS0_`

## remove `_ZN7WebCore16BlobRegistryImplC2ERKS0_`

## remove `_ZN7WebCore16BlobRegistryImplD0Ev`

## remove `_ZN7WebCore16BlobRegistryImplD1Ev`

## remove `_ZN7WebCore16BlobRegistryImplD2Ev`

## remove `_ZNK7WebCore16BlobRegistryImpl18getBlobDataFromURLERKN3WTF3URLE`

## remove `_ZN7WebCore16BlobRegistryImpl8blobSizeERKN3WTF3URLE`

## remove `_ZN7WebCore16BlobRegistryImpl17unregisterBlobURLERKN3WTF3URLE`

## remove `_ZN7WebCore16BlobRegistryImpl18appendStorageItemsEPNS_8BlobDataERKN3WTF6VectorINS_12BlobDataItemELm0ENS3_15CrashOnOverflowELm16ENS3_10FastMallocEEExx`

## remove `_ZN7WebCore16BlobRegistryImpl27populateBlobsForFileWritingERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERNS2_INS0_18BlobForFileWritingELm0ES4_Lm16ES5_EE`

## remove `_ZNK7WebCore12SharedBuffer4dataEv`

## remove `_ZN7WebCore8FormData21resolveBlobReferencesEPNS_16BlobRegistryImplE`

## remove `_ZNK7WebCore8FormData14asSharedBufferEv`
