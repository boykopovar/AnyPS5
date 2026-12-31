# libSceNKWebKit

## add Functional

- [WebCore::CredentialStorage values](../../../core/libs/prx/libSceNKWebKit/src/CredentialStorage.cpp) (libSceNKWebKit) - compared with builds of WebKit 610 with the changes of 3.00, 4.00 and 5.00, 613.1.17 and 616, not with a console module. `getFromPersistentStorage` returns an empty credential, as [CredentialStorageCurl.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/curl/CredentialStorageCurl.cpp) does. The others follow [CredentialStorage.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CredentialStorage.cpp) and keep its tables in the layout of the program's version, only an unused slot holds null texts instead of empty ones. A null partition name and a stored address without a path throw, where WebKit crashes or loops. Page loads keep their logins in a storage of their data store, not in the program's. Closes when: compared with a console module.
- [WebCore::NetworkStorageSession cookies from scripts and per host](../../../core/libs/prx/libSceNKWebKit/src/SessionCookies.cpp) (libSceNKWebKit) - compared with builds of WebKit 610 with the changes of 3.00, 4.00 and 5.00, 613.1.17 and 616, not with a console module. `setCookiesFromDOM`, `getHostnamesWithCookies` and both forms of `deleteCookiesForHostnames` follow [CookieUtil.cpp](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/curl/CookieUtil.cpp) and its neighbour `CookieJarDB.cpp` of 610.2.8; the first two exist under these names below 6.00 only. The cookies go through the store in memory. SQLite replaces broken surrogates in a cookie and drops a leading byte order mark; here the text stays as it is. A lifetime of zero keeps the cookie until the clock moves on, as there. Closes when: compared with a console module.
- [WebCore::collectVaryingRequestHeaders and verifyVaryingRequestHeaders with a NetworkStorageSession](../../../core/libs/prx/libSceNKWebKit/src/VaryingRequestHeaders.cpp) (libSceNKWebKit) - compared with the same builds of WebKit, not with a console module. Both follow [CacheValidation.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CacheValidation.cpp) and take the text for `Vary: Cookie` from the cookies of the session. Nothing in this library calls them, since it has no HTTP cache. Closes when: compared with a console module.

## remove `_ZN7WebCore17CredentialStorage24getFromPersistentStorageERKNS_15ProtectionSpaceE`

## remove `_ZN7WebCore17CredentialStorage27removeCredentialsWithOriginERKNS_18SecurityOriginDataE`

## remove `_ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS1_3URLE`

## remove `_ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS_15ProtectionSpaceE`

## remove `_ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS1_3URLE`

## remove `_ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS_15ProtectionSpaceERKNS1_3URLE`

## remove `_ZN7WebCore17CredentialStorage6removeERKN3WTF6StringERKNS_15ProtectionSpaceE`

## remove `_ZNK7WebCore17CredentialStorage22originsWithCredentialsEv`
