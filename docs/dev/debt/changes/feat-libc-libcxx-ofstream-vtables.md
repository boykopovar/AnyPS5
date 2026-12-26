# libc

## add Functional

- [Narrow libc++ basic_ofstream vtable and VTT](../../../core/libs/prx/libc/src/LibcxxOstream.cpp) (libc, NIDs `SaO4YZFkZxU` and `5iJWVPX8uUE`) match the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) `ios.instantiations.cpp.o` layout: 80-byte complete vtable with primary address point `+0x18`, secondary `basic_ios<char>` address point `+0x40`, virtual-base offsets `+/-0x1a0`, and virtual-base-adjusting destructor thunks, plus the 32-byte VTT referencing the complete vtable and `basic_ostream<char>` construction vtable. Complete destructors install both vptrs, destroy the embedded `basic_filebuf<char>` at `+0x08`, and destroy `ios_base` at `+0x1a0`. Console execution remains unverified.
