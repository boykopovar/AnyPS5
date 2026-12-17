# libSceHttp2

## add Functional

- [libSceHttp2 asynchronous option and timeout pointers](../../../core/libs/prx/libSceHttp2/Export.cpp) (libSceHttp2) - an unreadable `kqueue_option` in `sceHttp2SendRequestAsync` and `sceHttp2ReadDataAsync`, and an unreadable `timeout`, or an unwritable one when the wait has to block, in `sceHttp2WaitAsync` return `0x817B11FE` with `errno` preserved and nothing submitted or dequeued. A host-safety fallback: console behaviour on unmapped memory is unmeasured.
