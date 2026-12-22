# libSceAgcDriver

## add Functional

- [Persistent compute pipeline binaries](../../../core/libs/prx/libSceAgcDriver/Graphics/src/PipelineBinaryStore.cpp): binaries are off by default on the NVIDIA proprietary driver because its global-key query can corrupt callee-saved registers; exactly `APS5_UNSAFE_PIPELINE_BINARIES=1` overrides the gate, unless `APS5_NO_PIPELINE_BINARIES` is set. The persistent driver pipeline cache remains enabled. Other drivers retain guarded key queries, which cannot contain register corruption or unbounded writes. Capture is compute only; shaders below the word threshold use the legacy cache even if slow. Files over 256 MiB or with more than 64 binaries are not stored. Neither driver store has disk eviction. Driver changes need device-feature and ABI revalidation; source updates must regenerate shaders before selecting a binary by content. #11106 remains unverified.
