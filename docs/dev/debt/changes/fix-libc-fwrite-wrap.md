# libc

## change [fwrite]

- [fwrite](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - a `size` and `count` whose product overflows `size_t` no longer throws. A wrapped product of 0 returns 0 before the stream is read; a wrapped nonzero product returns 0 as an unsignaled short write instead of passing the wrapped byte count to `std::fwrite`. Firmware 4.03 `libc.prx` (`fwrite` at `0x6190`) multiplies without an overflow check and writes the wrapped byte count, so the nonzero rejection is a deliberate divergence (disassembly, not console measurement). A buffer at `0x10` faulted on a PS5 payload (firmware 11.60) in `fwrite` and `fread`; `fwrite` prepares with `GuestArenaPrepareHostRead_nid_no_patch` then checks `GuestReadable_nid_no_patch`; `fread` uses `GuestWritable_nid_no_patch`, reading through a host buffer and copying delivered bytes with `GuestCopyOut_nid_no_patch` when not fully writable; both call `GuestFault_nid_no_patch`.
