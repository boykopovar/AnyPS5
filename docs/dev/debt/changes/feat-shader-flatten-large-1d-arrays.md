# shader

## add Functional

- [1D image arrays past maxImageArrayLayers](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) (shader recompiler) - a load- or store-only 1D array whose viewed layer count exceeds the device limit binds as a `height = layers` 2D image (`flattened1DArray`), so the guest `(x, layer)` address becomes `(x, y)`; the plan and the specialized module use the same 2D binding. Only linear, single-mip, DCC-free resources are flattened, and any other oversized form still throws, as do 2D arrays past the limit and 8- or 16-bit atomic views, whose texel-locked emulation addresses neighbouring rows of one surface. Sampling such an array would filter across layers, and no title has been measured using the mode.
