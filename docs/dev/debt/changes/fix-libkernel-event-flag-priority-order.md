# libkernel

## add Functional

- [sceKernelSetEventFlag](../../../core/libs/prx/libkernel/EventFlag/src/EventFlag.cpp) (libkernel) - not measured on a console: that `EVF_ATTR_TH_PRIO` (0x02) serves the waiters by the priority they have when they start to wait, lower values first and equal ones in arrival order, is taken from the attribute's name and from `sceKernelSignalSema`, whose order across priorities is not measured either. A priority change during the wait does not move the waiter. The order matters only when a waiter clears bits another one waits for; without the attribute, or with `EVF_ATTR_TH_FIFO` (0x01), it is the arrival order.
