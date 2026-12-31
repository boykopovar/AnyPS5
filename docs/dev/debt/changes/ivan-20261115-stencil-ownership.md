# libSceAgcDriver

## add Functional

- [Stencil ownership handoff](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - Shared-stencil transitions across different formats, multisampled and nonmirrorable planes remain unverified. A plane that passes between surfaces of different sizes is stored to guest memory at every change; its cost in titles is not measured. A queued read that holds the plane during such a change can still lose a draw or a store, with and without host imports; some of these orders are right when the older surface is not stored at the change. Matching mirrorable owners transfer stencil publication while depth ownership remains independent. Console behavior and commercial titles have not been measured.
