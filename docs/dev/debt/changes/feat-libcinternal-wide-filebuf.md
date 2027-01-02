# libSceLibcInternal

## remove `_ZNSt13basic_filebufIcSt11char_traitsIcEED0Ev`

## remove `_ZNSt13basic_filebufIcSt11char_traitsIcEED1Ev`

## remove `_ZNSt13basic_filebufIcSt11char_traitsIcEED2Ev`

## remove `_ZNSt13basic_filebufIwSt11char_traitsIwEE8overflowEi`

## remove `_ZNSt13basic_filebufIwSt11char_traitsIwEE9pbackfailEi`

## remove `_ZNSt13basic_filebufIwSt11char_traitsIwEED0Ev`

## remove [_ZNSt13basic_filebufIwSt11char_traitsIwEED1Ev]

## remove [_ZNSt13basic_filebufIwSt11char_traitsIwEED2Ev]

## remove [_ZNSt13basic_filebufIwSt11char_traitsIwEE9_EndwriteEv]

## remove [_ZNSt13basic_filebufIwSt11char_traitsIwEE9underflowEv]

## add Functional

- [basic_filebuf<wchar_t>::overflow and pbackfail](../../../core/libs/prx/libSceLibcInternal/Filebuf.cpp) (libSceLibcInternal, NIDs `PjH5dZGfQHQ`, `NeiFvKblpZM`) follow the first [Microsoft STL `<fstream>`](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/fstream); not compared with a console module and not run on a console. The object layout is assumed to be that of `basic_filebuf<char>` with 2-byte elements, so the putback element at `0x88` moves the pending flag to `0x8a`. `overflow` throws `std::invalid_argument` when `do_out` returns an output end outside its 32-byte buffer. `GuestFault_nid_no_patch`, where that code dereferences the pointer: a null or unreadable object, next, end or first slot; an unreadable element before the get pointer; an unwritable put pointer below its end; and a codecvt with a null or unreadable vtable or a null or non-executable `do_out`.
- [basic_filebuf<wchar_t>::underflow and _Endwrite](../../../core/libs/prx/libSceLibcInternal/Filebuf.cpp) (libSceLibcInternal, NIDs `hXsvfky362s`, `cV6KpJiF0Ck`) share the code of `basic_filebuf<char>`, which follows a `libc.prx`, on the assumption that both instantiate the same template: an unshift that stays `partial` is repeated, with a larger buffer once it gives no bytes, where the first [Microsoft STL `<fstream>`](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/fstream) calls it once and returns false. They fault on the same inputs as the narrow functions. Not compared with a console module and not run on a console. Refilling needs `uflow`, which is not implemented for `wchar_t` here.
- [basic_filebuf destructors](../../../core/libs/prx/libSceLibcInternal/Filebuf.cpp) (libSceLibcInternal, NIDs `MYCRRmc7cDA`, `Yc2gZRtDeNQ`, `gOxGOQmSVU0`, `JJ-mkOhdook`, `XcuCO1YXaRs`, `aC9OWBGjvxA`) follow the first [Microsoft STL `<fstream>`](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/fstream); not compared with a console module and not run on a console. They do not store the `basic_filebuf` vtable in the object: the shift sequence is written without calling a derived `overflow`, but a codecvt that looks at the vtable pointer sees the derived one. The object is not reset after closing. `GuestFault_nid_no_patch`: a null or unreadable object, and with an open file a null or unreadable get-first slot; ending the conversion faults as `_Endwrite` does. An unreadable or misaligned locale implementation throws `std::invalid_argument`, as `locale`'s destructor does here.
