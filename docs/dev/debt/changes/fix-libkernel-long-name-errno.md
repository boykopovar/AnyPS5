# libkernel

## add Functional

- [scePthreadCreate and sceKernelCreateEqueue long names](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - `errno` is set to 63 with `ENAMETOOLONG` for a name of 32 bytes or more, as payload processes on a PS5 (firmware 11.60, one run per case) did for 32 and 33 bytes (thread) and 32 and 40 bytes (equeue). Success and a null equeue name leave it unchanged, as measured. `pthread_create_name_np` also leaves it unchanged, which is not measured, as are other failures and a title process.
