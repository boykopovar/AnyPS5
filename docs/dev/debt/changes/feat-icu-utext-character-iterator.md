# libSceIcu

## add Functional

- [CharacterIterator UText provider](../../../core/libs/prx/libSceIcu/UTextAccess.cpp) supplies the provider previously missing from the UText framework. It calls the guest ICU 68 virtual methods and follows [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utext.cpp) for read-only access. The caller must supply a working iterator. The provider does not implement missing methods of concrete subclasses. Unverified on a console. Closes when: compared with the console.
