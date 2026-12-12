# libSceAgcDriver

## add Opt-in draw paths

- [Labels on demand](../../../core/libs/prx/libSceAgcDriver/Graphics/src/LabelDemand.cpp) (`APS5_LABEL_DEMAND_TRAP`) - opt-in, Windows only. A pending label's page is read-trapped and its batch waits up to `APS5_LABEL_TRAPPED_FLUSH_US` (4 ms) instead of 100 µs. A poller that reads the label through another mapping of the same memory, or through a host import, does not fault and sees the label only at that deadline. A trap opened by a driver thread is noticed at most every 250 µs. Linux and macOS keep the old deadlines. Only measured on NVIDIA.
