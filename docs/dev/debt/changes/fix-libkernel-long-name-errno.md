# libkernel

## add Functional

- [scePthreadCreate and sceKernelCreateEqueue long names](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - `errno` is set to 63 with `ENAMETOOLONG` for a name of 32 bytes or more, as payload processes on a PS5 (firmware 11.60, one run per case) did for 32 and 33 bytes (thread) and 32 and 40 bytes (equeue). Success and a null equeue name left it unchanged there, and do here, except that on Linux a successful `scePthreadCreate` can leave 2 while it frees the stacks of finished detached threads. `pthread_create_name_np` always puts the previous value back, which is not measured, as are other failures and a title process.
