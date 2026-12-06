# libc

## add Functional

- [libc++ stream buffer transfers](../../../core/libs/prx/libc/src/LibcxxStreambufTransfer.cpp) (libc) - The firmware provider is unverified. RetroArch Azahar imports the narrow base `uflow`, `xsgetn`, and `xsputn` virtuals by name. The object layout, virtual slots, and EOF behavior follow the PS5 Payload SDK v0.42. If a non-EOF underflow leaves no readable get byte, the returned character is preserved. Invalid transfer ranges stop the transfer at the completed byte count. Full Azahar execution remains unverified.
