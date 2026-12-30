# libSceNKWebKit

## add Functional

- [WebCore::IdentifierRep::get and isValid](../../../core/libs/prx/libSceNKWebKit/src/IdentifierRep.cpp) (libSceNKWebKit) - [16-byte layout](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/bridge/IdentifierRep.h#L34-L66), threading and faults unverified on console. [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/bridge/IdentifierRep.cpp#L54-L109) and [616](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/bridge/IdentifierRep.cpp#L54-L109) intern 0 and -1 but exclude both from `isValid`. A mutex guards permanent IDs. Bad UTF-8 uses Latin-1 throughout. First spelling wins. Null names return null. Unreadable names throw. Host `isValid(nullptr)` is always false. [WTF release builds](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/HashTable.h#L688-L697) can match null to an empty bucket.

## remove | `_ZN7WebCore13IdentifierRep3getEPKc` | `r4wCfU5dxr4` |

## remove | `_ZN7WebCore13IdentifierRep3getEi` | `dwjYscuo6Tg` |

## remove | `_ZN7WebCore13IdentifierRep7isValidEPS0_` | `9HSHM5kvg64` |
