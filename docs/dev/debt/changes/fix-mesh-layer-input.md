# libSceAgcDriver

## add Functional

- [Layer behind a mesh shader without a free location](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (libSceAgcDriver) - a pixel shader behind a mesh shader whose inputs leave no location free reads the built-in Layer, which AMD's Windows driver can give stale values for (#32245). Behind a mesh shader, Layer otherwise goes through a per-primitive user location that the mesh program writes. Closes when: the driver reads the built-in correctly behind a mesh shader, or Layer reaches the pixel shader another way when every location is taken.

# shader

## add Functional

- [Mesh programs over the output budget with a Layer location](../../../core/shader/recompiler/Recompiler.cpp) (shader recompiler) - a mesh program whose outputs leave no room for the extra per-primitive Layer output is refused with the mesh output budget error, because its pixel shader has already been built to read that location. The check counts PointSize, ViewportIndex and Layer as one location each, which may be more than a driver uses; the budget of barycentric emulation on the mesh path does not count PointSize or ViewportIndex. Closes when: a refused mesh program falls back to the built-in by rebuilding its pixel shader without the location.
