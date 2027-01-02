# relinker

## change [Runtime-loaded modules]

- [Runtime-loaded modules](../../../core/relinker/relinker/src/guest/GuestModuleBuilder.cpp) (`--module-dir`): console order and arguments are unmeasured, and only Windows sweeps: its first load with start arguments starts every deferred module another needs (skipping failures). They map early for bindings. Linux defers their start to a load of the module or of a deferred module needing it; a standard SDK folder module is deferred when the executable imports `sceKernelLoadStartModule` and nothing needs it; its SDK-folder dependencies stay started. Windows defers them unless a module outside them or in an SDK folder needs them, even transitively; those start at startup without arguments. Loading a deferred module starts the deferred modules it needs, theirs and so on, once each, then itself (exceptions: see libkernel), with that load's arguments (#5621, null `argp`). A title that loads none starts none. On macOS, a module another module needs starts at startup without arguments.

# libkernel

## add Functional

- [Linux deferred dependency starts](../../../core/libs/prx/libkernel/Module/src/DynamicLoader.cpp) (libkernel) - a load of a deferred module from inside the start of one of its deferred dependencies, on the same thread, returns success without starting it when that start is part of starting the same module; it starts when the outer load reaches it. Otherwise, such as after a direct load of the dependency, the module starts at once, before that start finishes. A dependency's `module_start` result is discarded: only a start that throws fails the load, and later loads of the dependent then fail with `dlopen: deferred guest initialization failed or finalized`. A thread that loads a deferred module that has not started waits while another thread is starting one of its deferred dependencies, directly or through other deferred modules, which FreeBSD 11.4 rtld does not do, so a dependency start that waits on that thread hangs.
