# libSceAgcDriver

## change that a compute queue passes on another queue's recorded label store

- A [WAIT_REG_MEM](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Synchronization/WaitMemory.cpp) (libSceAgcDriver) the graphics queue passes on another queue's unexecuted label store is only remembered, not landed (landing costs PPSA01341 a quarter of its frame rate), so a fill behind it can be read early. A draw or dispatch that starts while its worker holds a remembered wait memory has not satisfied (or whose label is unmapped) compares its captured memory before it is recorded or queued, on the draw finisher too, and is prepared again once if it changed; with no such wait it compares only for a relocated draw-cache hit, a program with no registered header, or a capture served from a queued store's known values. Other draws and dispatches read a CPU write after their capture early. `APS5_LAND_WAITS_ALL_QUEUES=1` lands the remembered waits, except WAIT_REG_MEM_64.
