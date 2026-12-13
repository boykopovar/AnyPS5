# libSceIcu

## add Functional

- [SimpleFactory and ICUServiceFactory](../../../core/libs/prx/libSceIcu/SimpleFactory.cpp) (libSceIcu) - the thirteen `icu_68::ICUServiceFactory` and `icu_68::SimpleFactory` exports (`ICUServiceFactory::D0/D1/D2` and `SimpleFactory::C1/C2/D0/D1/D2`, `create`, `updateVisibleIDs`, `getDisplayName`, `getStaticClassID`, `getDynamicClassID`) follow ICU 78.1 [serv.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/serv.cpp), dispatching `currentID`, `cloneInstance`, and adopted `UObject` deletion through checked guest vtable calls. Null pointers or inaccessible memory throw `std::invalid_argument` preserving `errno`. Unverified on a console. Closes when: compared with the console.
