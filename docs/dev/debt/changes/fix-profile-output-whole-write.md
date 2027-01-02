# libc

## add Functional

- [Standard stream writes](../../../core/libs/prx/libc/src/LogFilePlatform.cpp) (libc) on Windows: the C runtime writes a text-mode stream in chunks of about 2 KiB, so when standard output and standard error share one file (`> log 2>&1`) a line longer than that can be split by a line of the other stream. `LogFileWriteStreamWhole_nid_no_patch` writes in one call and is used by the AGC profile writer only; `APS5_LOG_OUT`, `APS5_LOG_ERR` and `fprintf(stderr, ...)` lines longer than the chunk can still be split. Closes when: every log writer reaches the stream through one whole write.
