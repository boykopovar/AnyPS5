# libSceLibcInternal

## remove `ej+44l1PjjY`

## remove `m2lChTx-9tM`

## remove `bY9Y0J3GGbA`

## remove `rme+Po9yI5M`

## remove `jIvWFH24Bjw`

## remove `RV6sGVpYa-o`

## remove `0sHarDG9BY4`

## remove `6QU40olMkOM`

## add Functional

- [The remaining money_get<wchar_t> and money_put<wchar_t> constructors, money_put _Getcat and _Rep](../../../core/libs/prx/libSceLibcInternal/MoneyGetPut.cpp) (libSceLibcInternal, NIDs `ej+44l1PjjY`, `m2lChTx-9tM`, `bY9Y0J3GGbA`, `rme+Po9yI5M`, `jIvWFH24Bjw`, `RV6sGVpYa-o`, `0sHarDG9BY4`, `6QU40olMkOM`): the console module was not read and no title was seen calling these. The constructors install the same vtables as the implemented forms, `money_put<wchar_t>::_Getcat` mirrors `money_get<wchar_t>::_Getcat`, and `_Rep` writes the element `count` times through the iterator as Dinkumware's [xlocmon](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/xlocmon) does.
