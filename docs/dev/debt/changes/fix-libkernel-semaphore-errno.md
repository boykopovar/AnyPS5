# libkernel

## add Functional

- [Semaphore errno](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - a failure sets `errno` where payload processes on a PS5 (firmware 11.60, one run per case) did: 22 from `sceKernelCreateSema` for invalid counts, attribute 3 and a null name; 60, 22, 3 and 85 from `sceKernelWaitSema` for a timeout, an invalid `need`, a deleted or null handle and a cancel; 16 from `sceKernelPollSema` without enough tokens; 22 from `sceKernelSignalSema` above the maximum; 22 and 3 from `sceKernelCancelSema` for a count above the maximum and a null or unknown handle. Success and an unusable timeout pointer leave it unchanged, as measured. Unmeasured: other invalid attributes set 22, a cancel of a deleted handle sets 3. Not measured, so `errno` stays unchanged: poll and signal with a count of 0 or less or a dead handle, a poll above the maximum, `sceKernelDeleteSema`, and a wait ended by a delete. A title process was not measured.

## change ESRCH for a wait or cancel of one is unmeasured

- [sceKernelWaitSema, sceKernelPollSema, sceKernelSignalSema, sceKernelCancelSema, sceKernelDeleteSema](../../../core/libs/prx/libkernel/Semaphore/src/Semaphore.cpp) (libkernel) - handles are never-reused numbers counted from 1, not the console's IDs. A deleted handle returns `ESRCH` as on the console for a poll, a signal and a second delete ([measured](https://github.com/mattias800/prosper/blob/3ea5cb9a846b6dcd00f5073360462bbda4f72288/prosper/tests/data/console_oracle/kernel.golden.tsv#L17-L19)). A PS5 payload process (firmware 11.60, one run per case) returned it for a wait on a deleted or null handle and a cancel of a null or unknown one, and `EINVAL` for a wait with `need` 0, -1 or above the maximum, with the timeout unchanged, as here. Unmeasured: a cancel of a deleted handle, a poll, signal or delete of a null one, and a title process.

## remove Handles are pointers, so a non-null handle that is not a live semaphore
