# libSceLibcInternal

## remove [_ZNSt13basic_filebufIwSt11char_traitsIwEE5uflowEv]

## add Functional

- [basic_filebuf<wchar_t>::uflow](../../../core/libs/prx/libSceLibcInternal/Filebuf.cpp) (libSceLibcInternal, NID `VrXGNMTgNdE`) follows microsoft/STL [fstream](https://github.com/microsoft/STL/blob/219514876ea86491de191ceaa88632616bbc0f19/stl/inc/fstream#L490-L544), not the console's module or a console run. Assumed: the object layout of `basic_filebuf<char>` with a 2-byte putback element at `0x88`. A codecvt answering `noconv` throws through `NotImplemented_nid_no_patch`, because the source expects it only for `char`; an input end outside the bytes read throws `std::invalid_argument`. As in the source, a failed `ungetc` is ignored and its bytes are lost. The `codecvt<wchar_t>` vtable in [LocaleSupport.cpp](../../../core/libs/prx/libc/src/LocaleSupport.cpp) is empty, so a stream using it faults here. `GuestFault_nid_no_patch`: a null or unreadable object, get slot or buffered element, an unwritable get slot, an unreadable codecvt or vtable, or a null or non-executable `do_in`.
