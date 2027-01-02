# libc

## add Functional

- [swprintf_s, vswprintf_s, snwprintf_s and vsnwprintf_s buffer writes](../../../core/libs/prx/libc/src/FormattingWide.cpp) (libc) - the result is written with one `GuestCopyOut_nid_no_patch`, and a buffer that can't hold it raises a guest fault; on Linux the part before the inaccessible page may already be stored. The console's behaviour for such a buffer is not measured.
