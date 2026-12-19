# libc

## change [std::filesystem::_Xfilesystem_error]

- [std::filesystem::_Xfilesystem_error](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libSceLibcInternal, implemented in libc) - the thrown 0x90-byte `filesystem_error` keeps this library's `runtime_error` message at 0x08, where the SDK 7.00 `libc.prx` that PPSA06416 ships (`B0CeIhQty7Y` at 0x80270, `C6-7Mo5WbwU` at 0x80490, read from disassembly and not run on a console) keeps a `std::string` up to 0x30. The base `system_error` code at 16 is initialized alongside the module's code at 0x30 and paths at 0x40 and 0x68.
