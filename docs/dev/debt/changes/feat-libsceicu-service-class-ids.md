# libSceIcu

## add Functional

- [ICU service class identifiers](../../../core/libs/prx/libSceIcu/ServiceClassIds.cpp) (libSceIcu) - `getStaticClassID` of `EventListener`, `ServiceListener`, `ICUServiceKey`, `LocaleKey`, `SimpleFactory`, `LocaleKeyFactory`, `SimpleLocaleKeyFactory`, `ICUResourceBundleFactory` and `UStringEnumeration` returns the address of a private byte per class, as `UOBJECT_DEFINE_RTTI_IMPLEMENTATION` does in ICU 68.2; the console's own addresses are unmeasured. The other members of these classes stay NotImplemented: the service keys, factories and `UStringEnumeration` hold a guest `UnicodeString` or `Locale`, and `EventListener` and `ServiceListener` objects exist only when guest code builds them. Unverified on a console. Closes when: compared with the console.
