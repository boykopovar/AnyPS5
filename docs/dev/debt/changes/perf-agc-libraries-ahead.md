# libSceAgcDriver

## add Functional

- [First-visit library builds queued from the worker](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) - when the worker hands a pipelined draw to the draw-commit thread, it queues the draw's first-visit shader library build at the front of the prebuild pool (`APS5_NO_LIBRARIES_AHEAD=1` leaves it to the draw-commit thread; nothing is queued with `APS5_PIPELINED_DRAWS=0`). The draw-commit thread still builds a first visit itself when the pool has not started it, and waits for one the pool is building. Not queued: pipelined indirect draws whose CPU path copies their stages, and draws with a stage the worker built for that draw alone (barycentric geometry or tessellation stages). Closes when: those draws are queued too.
