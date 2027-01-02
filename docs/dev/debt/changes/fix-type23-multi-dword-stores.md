# shader

## change [Buffer descriptor type]

- [Buffer descriptor type](../../../core/shader/recompiler/Optimization/src/ResourceMaterializer.cpp) - a V# TYPE (word 3 bits 30-31) other than 0 throws `buffer descriptor uses an unsupported type` unless covered: TYPE 2/3 vector loads keep the previous destination (runtime V#s too; D16 keeps halves; subdword keeps the full VGPR); TYPE 2/3 vector stores and atomics without a used result are dropped; non-load indexed TYPE 3 uses the entry below; atomics with a result keep the destination VGPR and throw unless indexed; LDS-target loads throw. TYPE 0 with FORMAT 0 returns 0/writes nothing. Scalar loads ignore TYPE, but mixed scalar/vector, formatted, written or atomic accesses depend on the check; scalar-only buffers materialize as TYPE 0. Measured on PS5 12.20 and gfx1010/gfx1036. TYPE 1 faults on PS5. Unmeasured: FORMAT above 77, GCN shaders, non-indexed run-time V#s, discarded `tbuffer_*`, `ADD_TID` on TYPE 3. Closes when measured on PS5.
