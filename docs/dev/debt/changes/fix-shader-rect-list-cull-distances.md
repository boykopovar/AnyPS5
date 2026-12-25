# shader

## add Functional

- [Cull distances of rectangle lists](../../../core/shader/recompiler/SpirvBackend/include/SpirvBackend/SpirvCullDistances.hpp) (shader recompiler) - the generated rect-list, barycentric geometry and barycentric tessellation stages discard a primitive when one enabled cull distance is below zero at all three guest vertices, as AMD's register reference words `CULL_DIST_ENA`; the reconstructed fourth corner of a rectangle takes no part. Checked on llvmpipe only, not measured on a console. Closes when a console draw of a rectangle whose fourth corner alone is inside confirms it.
