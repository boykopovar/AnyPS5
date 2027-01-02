# libSceAgcDriver

## add Functional

- [Depth planes in a frame capture](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - the recorder reads single-sample depth and stencil planes only the host's images hold into the first memory delta. Multisampled planes, depth and stencil planes in another swizzle than `SW_MODE` 24 and planes in GCN layouts are only counted (`depth_planes_left`). The planes' HTILE is recorded as the title's memory holds it.
