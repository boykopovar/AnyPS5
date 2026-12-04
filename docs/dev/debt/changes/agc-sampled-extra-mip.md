# shader

## add Functional

- [Single extra mip loads](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) use a sampled view of the separate storage backing for plain static RDNA 2D and 2D-array `image_load` with equal base and last levels. This uses the storage path's layout, format and writable guest memory requirements. It supports color surfaces without compression metadata. Image tables, mixed operations, explicit mip loads, and multi-level views with an extra base remain unsupported for this path. Console behavior and the standalone SAROS title run remain unverified.
