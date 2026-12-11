# libc

## add Functional

- [libc++ stream buffer transfers](../../../core/libs/prx/libc/src/LibcxxStreambufTransfer.cpp) (libc) - The firmware provider is unverified. RetroArch Azahar imports the narrow base `uflow`, `xsgetn`, and `xsputn` virtuals by name. The object layout, virtual slots, and EOF behavior follow the PS5 Payload SDK v0.42. After non-EOF underflow, the SDK advances the get cursor and reads the old byte regardless of the advertised end. An inaccessible get byte or a get cursor field that cannot be read or advanced uses the project guest fault path. Invalid transfer ranges stop the transfer at the completed byte count. Full Azahar execution remains unverified.
