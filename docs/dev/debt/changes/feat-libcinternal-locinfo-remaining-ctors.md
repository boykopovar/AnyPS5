# libSceLibcInternal

## remove `WkAsdy5CUAo`

## remove `2aSk2ruCP0E`

## remove `ReK9U6EUWuU`

## remove `i180MNC9p4c`

## add Functional

- [The remaining _Locinfo constructors and _Addcats](../../../core/libs/prx/libSceLibcInternal/LocaleObjects.cpp) (libSceLibcInternal, NIDs `WkAsdy5CUAo`, `2aSk2ruCP0E`, `ReK9U6EUWuU`, `i180MNC9p4c`): the console module was not read and no title was seen calling these. As the other `_Locinfo` constructors they accept only `"C"`, so `_Addcats` checks its arguments and returns the object unchanged; other names, categories outside `0x3f` and null or unreadable arguments throw `std::invalid_argument`.
