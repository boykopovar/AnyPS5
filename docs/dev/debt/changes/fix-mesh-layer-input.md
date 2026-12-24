# libSceAgcDriver

## add Functional

- [Layer behind a mesh shader](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (libSceAgcDriver) - a pixel shader behind a mesh shader reads Layer from a per-primitive user location that the mesh program writes, because AMD's Windows driver gives stale values for the built-in there (#32245). When the pixel shader's inputs leave no location free, it reads the built-in instead, which can be stale on that driver. A mesh program whose outputs leave no room for the extra per-primitive output is refused with the mesh output budget error rather than falling back to the built-in, because the pixel shader has already been built for the location. The budget counts PointSize, ViewportIndex and Layer as one location each, which may be more than a driver uses. Closes when: a refused mesh program falls back to the built-in by rebuilding its pixel shader without the location, or the driver reads the built-in correctly.
