# libc

## add Unknown function info

- [seed48 and lcong48 inputs](../../../core/libs/prx/libc/src/Random.cpp) (libc) - the seed words and the lcong48 parameters are copied in with `GuestCopyIn_nid_no_patch` before the rand48 state changes; a non-null array that cannot be read calls `GuestFault_nid_no_patch` with `errno` preserved and leaves the state alone, since the console's `libSceLibcInternal.sprx` (`J03950001`, 0x6F460 and 0x6F420) dereferences the argument without a check, as it does a null one. Not measured on a console.
