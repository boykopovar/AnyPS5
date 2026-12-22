# shader

## change [Nested image tables]

- [Nested image tables](../../../core/shader/recompiler/Optimization/src/ResourceTracker.cpp) support a V# loaded through a pointer from one scalar-buffer record origin, then an independently indexed T# or S#. A low-pointer Phi may merge the origin with constants; an uncaptured 64-bit pointer faults on the GPU. A V# may feed several buffer handles whose reads are all words of T#s or S#s planned from it, each at its own offset. A T# or S# word with another use is reread through the guest's V# at dispatch, and may differ from the snapshot. Refused: other origins, data reads through the V#, deeper nesting. A snapshot scans at most 524288 parent records (shared records count once) and 1048576 inner key slots; equal V#s share a child. The map is at most 32 MiB. Readback is synthetic (#6191); titles are unverified.

## add Functional

- [Nested image table children](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp): a T# reached through a nested child is materialized from its raw words, without registered `resourceViews`, so a 1D array past `maxImageArrayLayers` sampled through one keeps its raw descriptor.
- [Scalar loads through a 64-bit base off a DWORD boundary](../../../core/shader/recompiler/ImageTableAbi.hpp) (`s_load_*` and the BDA anchor reads, shader recompiler) drop the base's two low bits and the offset's two low bits separately, `(base & ~3) + (offset & ~3)`, the convention `s_buffer_load` is measured to use on the console. This path is not measured: no console run has loaded through a pointer with low bits 1 to 3.
