# libSceLibcInternal

## remove `UQPicLg8Sx8`

## remove `uqLGWOX7-YE`

## remove `4GbIwW5u5us`

## remove `MB1VCygerRU`

## add Functional

- [basic_ios init and wide basic_ostream sentry](../../../core/libs/prx/libSceLibcInternal/StreamInit.cpp) (libSceLibcInternal, NIDs `UQPicLg8Sx8`, `uqLGWOX7-YE`, `4GbIwW5u5us`, `MB1VCygerRU`) - not compared with the console's module and no title is known to import them. They follow [Microsoft STL](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/ostream). Inferred: `basic_ios` buffer, tie and fill at `0x40`, `0x48` and `0x50`; `skipws` `0x1` and `unitbuf` `0x2000`, from [GNU libio](https://github.com/bminor/glibc/blob/glibc-2.23/libio/libio.h#L125-L141), whose other flags except `boolalpha` match; virtual slots 2, 3 and 14 for `_Lock`, `_Unlock` and `sync`. `init` throws `NotImplemented` when the global locale is not the classic one, which is all the `ios_base` destructor accepts. An exception from `_Unlock` leaves the sentry destructor, where the source terminates.
