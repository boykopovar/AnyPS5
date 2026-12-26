# libSceAgcDriver

## add Opt-in draw paths

- [Labels on demand](../../../core/libs/prx/libSceAgcDriver/Graphics/src/LabelDemand.cpp) (`APS5_LABEL_DEMAND_TRAP`) - opt-in, Windows only. A pending label's page is read-trapped and its batch waits up to `APS5_LABEL_TRAPPED_FLUSH_US` (4 ms) instead of 100 µs. A poller that reads the label through another mapping of the same memory, or through a host import, does not fault and sees the label only at that deadline. A trap opened by a driver thread is noticed at most every 250 µs. Linux and macOS keep the old deadlines. Only measured on NVIDIA. With the switch on, SuperTuxKart on an RTX 2060 had 0.4 s `acquire_fence_wait` stalls about every 2 s, of unknown cause; the traps therefore stop arming after 64 batches in which no pending label reached a deadline, so a title that keeps them armed can still stall. 64 is not tuned.
