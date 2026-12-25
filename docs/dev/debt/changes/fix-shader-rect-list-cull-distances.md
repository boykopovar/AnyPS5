# shader

## add Functional

- [Cull distances of rectangle lists](../../../core/shader/recompiler/SpirvBackend/include/SpirvBackend/SpirvCullDistances.hpp) (shader recompiler) - the generated rect-list, barycentric geometry and barycentric tessellation stages discard a primitive when one enabled cull distance is below zero at all three guest vertices, as AMD's register reference words `CULL_DIST_ENA`; the reconstructed fourth corner of a rectangle takes no part. For these stages the vertex shader's `gl_CullDistance` becomes an output at the first free locations, because AMD's Windows driver on RDNA2 (26.12.1, gfx1036) did not discard with the built-in as their input. A vertex shader without that many free locations in a row throws. Not measured on a console. Closes when a console draw of a rectangle whose fourth corner alone is inside confirms the rule.
