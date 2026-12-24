# libSceAgcDriver

## add Functional

- [Depth planes in a frame capture](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - the recorder reads single-sample depth and stencil planes that only the host's images hold back into the first memory delta. Multisampled planes, 16-bit planes in another swizzle than `SW_MODE` 24 and planes in GCN layouts are only counted (`depth_planes_left`). A 16-bit plane is taken for every 64 KiB unit the write tracker did not see written since the plane's last bind, and the tracker does not see every write, so a unit the title reused after that bind can be recorded with the old depth. The planes' HTILE is recorded as the title's memory holds it.
