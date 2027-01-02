# libkernel

## change [Host game mode on Windows]

- [Host game mode on Windows](../../../core/libs/prx/libkernel/System/src/HostPerformanceProcess.cpp) (libkernel) - `APS5_GAME_MODE` makes no request on Windows: `on` logs that the host has no game mode request and `auto` stays silent. The process already opts out of power throttling of its timer resolution and execution speed in Time.cpp; Windows Game Mode behaviour for the process is unmeasured.
