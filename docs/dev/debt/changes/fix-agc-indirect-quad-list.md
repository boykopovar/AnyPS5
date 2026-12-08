# libSceAgcDriver

## change [Quad-list primitives]

- [Quad-list primitives](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver): primitive type 19 (DI_PT_QUADLIST, 0x13) translates to Vulkan triangle lists by generating 6 indices per 4-vertex quad in a synthetic 32-bit index buffer during draw input preparation (triangles (0, 1, 2) and (0, 2, 3) for first provoking vertex; (0, 1, 3) and (1, 2, 3) for last provoking vertex). Incomplete trailing vertices (< 4) are discarded. An indirect quad-list draw reads its records on the CPU (counted as `IndirectDrawPath::QuadList` unless another rule sends it there) and draws each as a direct quad-list draw, so it has the limits of that path, including the stale reads described under CPU reads behind an address-based build; for quad lists the primitive restart bit is ignored and no draw recipe is recorded. Console behavior for incomplete quads has not been measured on hardware.
