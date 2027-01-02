# libSceNgs2.native

## add Functional

- [NGS2 detached rack buffers](../../../core/libs/prx/libSceNgs2.native/src/System.cpp) - A rack that outlives its system stays findable until it is destroyed or a new system, rack or job pool is placed over its buffer. A rack dropped this way does not run its custom module cleanup handlers and its host-side voice storage is not freed. Using the handle of a rack whose buffer the title has unmapped still reads that buffer. What a console does in these cases is not measured.
