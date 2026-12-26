# libSceAgcDriver

## add Functional

- [Depth planes in a frame capture](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - the recorder reads single-sample depth and stencil planes that only the host's images hold back into the first memory delta. Multisampled planes, depth and stencil planes in another swizzle than `SW_MODE` 24 and planes in GCN layouts are only counted (`depth_planes_left`). A 16-bit plane is taken for every 64 KiB unit the write tracker did not see written since the plane's last depth write (the earlier of the two when one depth surface took the plane from another, and a unit written between the two counts the plane in `depth_planes_left`), and only while the tracker watches the whole plane; the tracker sees the title's CPU stores, not every write, so a unit rewritten another way after that depth write can be recorded with the old depth. The planes' HTILE is recorded as the title's memory holds it.
