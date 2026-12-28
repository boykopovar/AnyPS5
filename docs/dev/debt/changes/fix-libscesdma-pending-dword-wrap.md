# libSceSdma

## change cancelling a queue of more than 65535 dwords

- [libSceSdma](../../../core/libs/prx/libSceSdma/Export.cpp): the behaviour of Open, Close, the linear, fill and L2L window copies, fences and queue mode is not measured on a console. Copies run on the CPU when the queue is kicked, so a blocking call returns after they finish and the ring and fence area of the working buffer are never written. The order of source and destination and the fill size bit are read through AMD's public SDMA packet layouts. A fill with a pattern whose bytes differ throws in the default fill size and on unaligned ranges, and window fields outside their packet widths and commands larger than the ring throw. Copies read guest memory directly, without waiting for GPU work that writes the source. A null handle in Open returns InvalidArgument as a host-safety fallback, unmeasured on a console.
