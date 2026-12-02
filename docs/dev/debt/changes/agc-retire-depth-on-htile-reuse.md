# libSceAgcDriver

## add Unknown function info

- [Native multisampled depth under a reused HTILE](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - not measured on the console. Binding a depth target whose HTILE range overlaps the HTILE of a live native multisampled depth surface with another layout ends that surface: its host-only depth and stencil are dropped, not stored to guest memory, and a later bind of the older target starts from guest memory. What the older planes hold on the console after their HTILE words are rewritten for another target is not measured.
