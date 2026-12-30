# libSceNKWebKit

## add Functional

- [WebCore::CredentialStorage values](../../../core/libs/prx/libSceNKWebKit/src/CredentialStorage.cpp) (libSceNKWebKit) - compared with builds of WebKit 610 with the changes of 3.00, 4.00 and 5.00, 613.1.17 and 616, not with a console module. `getFromPersistentStorage` returns an empty credential, as [CredentialStorageCurl.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/curl/CredentialStorageCurl.cpp) does. The others follow [CredentialStorage.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CredentialStorage.cpp) and keep its tables in the layout of the program's version, only an unused slot holds null texts instead of empty ones. A null partition name and a stored address without a path throw, where WebKit reads through a null pointer or loops. Nothing in this library asks this storage. Closes when: compared with a console module.

## remove `_ZN7WebCore17CredentialStorage24getFromPersistentStorageERKNS_15ProtectionSpaceE`

## remove `_ZN7WebCore17CredentialStorage27removeCredentialsWithOriginERKNS_18SecurityOriginDataE`

## remove `_ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS1_3URLE`

## remove `_ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS_15ProtectionSpaceE`

## remove `_ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS1_3URLE`

## remove `_ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS_15ProtectionSpaceERKNS1_3URLE`

## remove `_ZN7WebCore17CredentialStorage6removeERKN3WTF6StringERKNS_15ProtectionSpaceE`

## remove `_ZNK7WebCore17CredentialStorage22originsWithCredentialsEv`
