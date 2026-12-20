# libkernel

## add Functional

- [sceKernelRaiseException](../../../core/libs/prx/libkernel/System/src/Exception.cpp) on Windows reaches a target blocked in the `WSAPoll` of a blocking socket receive or send ([Udp.cpp](../../../core/libs/prx/libkernel/Socket/src/Udp.cpp)), of `sceNetEpollWait` or of a libSceNet send or receive ([Export.cpp](../../../core/libs/prx/libSceNet/Export.cpp)) within 10 ms: those waits poll in 10 ms slices and run the queued deliveries after each slice that ends with nothing ready, through `KernelReapRaisedDeliveries_nid_no_patch` from libSceNet; a wait that ends delivers when its thread returns to guest code. Other host polls that guest threads reach (the libkernel equeue and `select` polls, the remaining libSceNet polls) are not sliced and deliver only when they return to guest code. The 10 ms slice is a host choice. PPSA28769 stopped on its loading screen when the IL2CPP collector's suspend never reached two threads blocked in socket polls
