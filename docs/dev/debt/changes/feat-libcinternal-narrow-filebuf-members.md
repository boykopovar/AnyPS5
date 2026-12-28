# libSceLibcInternal

## remove `_ZNSt13basic_filebufIcSt11char_traitsIcEE4syncEv`

## remove `_ZNSt13basic_filebufIcSt11char_traitsIcEE5uflowEv`

## remove `_ZNSt13basic_filebufIcSt11char_traitsIcEE8overflowEi`

## remove [_ZNSt13basic_filebufIcSt11char_traitsIcEE9pbackfailEi]

## add Functional

- [basic_filebuf<char> uflow, overflow, pbackfail and sync](../../../core/libs/prx/libSceLibcInternal/Filebuf.cpp) (libSceLibcInternal, NIDs `jfr41GGp2jA`, `oYMRgkQHoJM`, `jerxcj2Xnbg` and `VNaqectsZNs`) were not compared with the console's `libSceLibcInternal.sprx` and no title was seen calling them. They follow the Microsoft STL [__msvc_filebuf.hpp](https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/__msvc_filebuf.hpp) on the object layout `underflow` and `_Endwrite` already use, with this library's `fgetc`, `fputc`, `ungetc`, `fwrite` and `fflush`; unreadable object fields fault. `seekoff`, `seekpos`, `setbuf` and the destructors stay stubs
