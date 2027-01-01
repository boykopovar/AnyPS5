# libSceAgcDriver

## add Functional

- [Depth plane whose write watch fails](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - depth draws not yet stored to guest memory can be lost when the system fails to report the writes of a watched depth plane, when a pending result cannot be published while its memory leaves the watch, or when a map-time import takes the memory out of the watch just as a store of the plane is noted. Whether the CPU wrote to the plane is then unknown, so guest memory wins and the plane is reloaded from it. Closes when: the bytes of the last store or reload are known on these paths too, so a plane the CPU did not write keeps its draws.
