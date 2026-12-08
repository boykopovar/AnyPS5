# libSceLibreSsl3

## add Functional

- [ERR_print_errors_fp](../../../core/libs/prx/libSceLibreSsl3/src/ErrorPrinting.cpp) (libSceLibreSsl3) - writes each queued error through `ERR_print_errors_cb` to a guest `FileStream` with `fwrite`, as LibreSSL `err_prn.c` does, so each line matches the callback output (`<thread>:<error>:<file>:<line>:`). A null stream does nothing on an empty queue and otherwise faults after taking the first error off the queue, where LibreSSL's `fprintf` dereferences it. The console text formatting is unverified. Closes when: compared with the console.
