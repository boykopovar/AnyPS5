# libSceAgcDriver

## add Functional

- [Unit shadows outside the write watch](../../../core/libs/prx/libSceAgcDriver/Graphics/src/UnitShadow.cpp) (libSceAgcDriver) - a store whose own stamp ends the write watch of its memory puts the retiled bytes into the import at once. A unit marked earlier whose memory leaves the write watch before its publish still counts as written by the CPU: its retiled bytes are dropped.
