# libSceLibreSsl3

## add Functional

- [BIO_meth_set_* callbacks](../../../core/libs/prx/libSceLibreSsl3/src/BioMethod.cpp) (libSceLibreSsl3) - the write, read, ctrl, create and destroy setters store the callback into the caller's method record through a checked copy, keeping `errno`; a null or unwritable record calls `GuestFault_nid_no_patch`, keeping `errno`, as LibreSSL stores through it without a check. Not measured on the console.
