# libSceLibreSsl3

## add Functional

- [AES_wrap_key and AES_unwrap_key buffers](../../../core/libs/prx/libSceLibreSsl3/src/AesWrap.cpp) (libSceLibreSsl3) - the key schedule, IV and input are copied in once, the rounds run on host buffers, and the result is written out once through checked copies, so overlapping input and output still work. A null or unreadable key, IV or input, or a null or unwritable output, calls `GuestFault_nid_no_patch`, keeping `errno`, as LibreSSL faults there; the output is left unchanged, where LibreSSL may already have written part of it. Not measured on the console.
