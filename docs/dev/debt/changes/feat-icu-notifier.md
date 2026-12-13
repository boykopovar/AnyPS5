# libSceIcu

## add Functional

- [ICUNotifier](../../../core/libs/prx/libSceIcu/Notifier.cpp) (libSceIcu) - the seven `icu_68::ICUNotifier` exports (`C2Ev`, `D0Ev`, `D1Ev`, `D2Ev`, `addListener`, `removeListener`, `notifyChanged`) follow ICU 78.1 [servnotf.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/servnotf.cpp) using a mutex-protected host listener registry keyed by guest notifier address (leaving the private `UVector* listeners` slot null) and dispatching `acceptsListener`/`notifyListener` through the guest vtable. Null receivers or inaccessible memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
