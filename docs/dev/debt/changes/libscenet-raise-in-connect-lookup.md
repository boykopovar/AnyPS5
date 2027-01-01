# libSceNet

## add Functional

- [sceNetConnect and the resolver lookups](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) keep waiting on Windows after a handler raised with `sceKernelRaiseException` has run. Whether a console ends them early is not measured. The handler runs within 10 ms, a host choice; reverse lookups (`sceNetResolverStartAton`) still run it only when they return. A lookup runs on a host thread of its own
