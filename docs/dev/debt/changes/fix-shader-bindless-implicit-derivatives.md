# shader

## add Image operations

- [Bindless fragment sampling](../../../core/shader/recompiler/Recompiler.cpp) - targets without fragment quad and ballot support use conventional image tables for fragment shaders. Runtime-only addresses that cannot use a conventional table are refused. Closes when: the heap supports implicit derivatives on those targets.
- [Runtime image addresses](../../../core/shader/recompiler/Recompiler.cpp) - a runtime-only image or sampler address is refused during compilation if its image has no supported heap mode after static interface validation. Closes when: those operations have a supported bindless or conventional lowering.

- [GCN image tables](../../../core/shader/recompiler/Recompiler.cpp) - GCN guests use conventional image tables because the heap key masks RDNA feedback bits in words that carry GCN descriptor state. Closes when: heap keys preserve GCN fields and mode matching and texture decoding use normalized descriptors.
