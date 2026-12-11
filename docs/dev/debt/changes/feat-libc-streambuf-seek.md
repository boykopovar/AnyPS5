# libc

## add Functional

- [libc++ stream buffer seek defaults](../../../core/libs/prx/libc/src/LibcxxStreamPosition.cpp) (libc) - The firmware provider is unverified. RetroArch Azahar imports the two base `basic_streambuf<char>` seek virtuals by name. Their failed position has 128 zero state bytes followed by a signed 64-bit offset of -1, as in the homebrew SDK.
