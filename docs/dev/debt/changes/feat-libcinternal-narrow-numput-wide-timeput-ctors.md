# libSceLibcInternal

## remove `Hg1im-rUeHc`

## remove `LAEVU8cBSh4`

## remove `Mniutm2JL2M`

## remove `1gYJIrfHxkQ`

## remove `oi3kpQPqpMY`

## remove `b1LciG4lUUk`

## remove `uXj-oWD2334`

## remove `yAobGI2Whrg`

## remove `RNmYVYlZvv8`

## remove `iTODM3uXS2s`

## add Functional

- [num_put<char> and time_put<wchar_t> constructors](../../../core/libs/prx/libSceLibcInternal/FacetPut.cpp) (libSceLibcInternal, NIDs `Hg1im-rUeHc`, `LAEVU8cBSh4`, `Mniutm2JL2M`, `1gYJIrfHxkQ`, `oi3kpQPqpMY`, `b1LciG4lUUk`): the console module was not read and no title was seen calling these. `num_put<char>` installs `_ZTVSt7num_putIc` from libc, `time_put<wchar_t>` (in `TimeGetFields.cpp`) the vtable its `(size_t)` constructor installs; both write the 64-bit reference count and do not read the `_Locinfo` beyond rejecting a null one. A null object or `_Locinfo` is a guest fault.
- [num_get<char> constructors](../../../core/libs/prx/libSceLibcInternal/NumGet.cpp) (libSceLibcInternal, NIDs `uXj-oWD2334`, `yAobGI2Whrg`, `RNmYVYlZvv8`, `iTODM3uXS2s`): the console module was not read and no title was seen calling these. They install the vtable that `num_get<char>::_Getcat` installs, write the 64-bit reference count and do not read the `_Locinfo` beyond rejecting a null one. A null object or `_Locinfo` is a guest fault.
