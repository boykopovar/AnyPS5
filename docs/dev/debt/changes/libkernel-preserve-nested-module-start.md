# libkernel

## add Functional

- [Nested module starts](../../../core/libs/prx/libkernel/Module/src/Module.cpp) - each sceKernelLoadStartModule call saves and restores the current thread's module arguments and start result across recursive loads and exceptions. A Windows fixture checks that a dependency's nested load returns with the enclosing arguments intact. Console ordering and the handling of start results across several initializers in one load have not been measured.
