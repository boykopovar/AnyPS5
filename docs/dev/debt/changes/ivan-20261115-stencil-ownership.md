# libSceAgcDriver

## add Functional

- [Stencil ownership handoff](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - Shared-stencil transitions across different formats, multisampled and nonmirrorable planes remain unverified. A plane that passes between surfaces of different sizes is stored to guest memory at every change; its cost in titles is not measured. With host imports, a queued read that holds the plane during such a change can still lose a draw. Matching mirrorable owners transfer stencil publication while depth ownership remains independent. Console behavior and commercial titles have not been measured.
