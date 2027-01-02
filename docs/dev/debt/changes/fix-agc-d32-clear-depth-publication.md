# libSceAgcDriver

## add Functional

- **[Native multisample depth publication pending clears]:** [`DepthSurface.cpp`](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) realizes tracked full fills and armed HTILE clears for publishable D32 and D16 owners. Publication synchronizes matching queued HTILE mask dispatches without holding the surface list lock. Unarmed, discarded and unsupported fast-clear transitions, mask clears with a separate stencil plane, partial or mixed HTILE/stencil fills and racing guest writes are still rejected. Sample-preserving D16S8 publication remains unsupported. A queued HTILE dispatch still cannot be settled on a thread without its active recorder.
