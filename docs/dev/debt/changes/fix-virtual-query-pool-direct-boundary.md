# libkernel

## add Unknown function info

- The PS5 [range boundaries for a pool commit spanning direct memory](../../../core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp) are unmeasured. On the host, a direct mapping interrupts the pool range so walking the reported ranges visits that mapping.
