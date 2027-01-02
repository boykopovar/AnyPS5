# libc

## change [ios_base standard streams]

- [ios_base standard streams](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc) `_Addstd` queues the stream in the standard stream table of Dinkumware [ios.cpp](https://github.com/ganboing/crt.vc12/blob/master/src/ios.cpp) (`stdstr`, `stdopens`, `_Addstd`, `_Ios_base_dtor`): it takes the first of slots 1 to 7 that is free or already holds the stream, and slot 8 (`NSTDSTR`) when none is, so slot 8 is shared by every stream past the first seven and registration never fails. It stores the 1-based slot index in the guest `IosBase::standardStream` (Dinkumware's `_Stdstr`, where 0 means not a standard stream) and counts the stream objects registered per slot; registering the same stream again reuses its slot and raises its count. Measured on a PS5 (firmware 13.60) from a homebrew payload calling the system `libSceLibcInternal` export: in a process whose own standard streams already hold slots 1 to 7, twelve distinct streams and a repeated one all get 8, written as a 64-bit value at offset 0x8 with no other byte of the object touched; the assignment of slots 1 to 7 to fresh streams is not observable there and follows VC12. The counts are `int`, not VC12's `char`, and the registration and the destructor lock the table where VC12 locks only `_Addstd`; a slot index past the table throws in the destructor instead of indexing out of bounds. The destructor decrements its slot's count and suppresses the rest of the destruction while the count stays positive, as `_Ios_base_dtor` does, and the slots of destroyed streams keep their pointer and stay reserved for that stream, as `stdstr` does. The streams themselves are destroyed by the title's own code as it registers them through `__cxa_atexit`; when the last reference closes, the stream is destroyed as a non-standard one is.

## add Functional

- [ios_base destructor](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc, NID `P8F2oavZXtY`) follows the `libc.prx` bundled with PPSA02681 (`0xc3d60`, read from disassembly, not run on a console): it calls the callbacks at 0x30 with event 0, the stream and their index, frees the lists at 0x28 and 0x30, releases the locale in the slot at 0x38 unless that is the classic one, and frees the slot. Two differences: the module first stores the `ios_base` vtable, which this libc does not export, and it leaves the slot pointer in the object, where this clears it.

# libSceLibcInternal

## change [_ZNSt8ios_baseD1Ev]

- [_ZNSt8ios_baseD1Ev](../../../core/libs/prx/libSceLibcInternal/IosBase.cpp) (libSceLibcInternal, NID `X9D8WWSG3As`) is the complete-object destructor of `ios_base`, which has no virtual bases, so the [Itanium C++ ABI](https://itanium-cxx-abi.github.io/cxx-abi/abi.html#definitions) makes it do the same work as the base-object `D2` destructor; it runs the `libc` export of that `D2` name, described in the libc debt file. The console's `libSceLibcInternal.sprx` was not read and no title was seen calling it
