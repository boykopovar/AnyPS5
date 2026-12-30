# shader

## add Functional

- [Indexed shader buffer descriptors](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (libSceAgcDriver) - read-only vector loads through TYPE 3 keep their destination VGPR without reading memory, closing the load mismatch seen in PPSA38500. Non-load accesses (mixed scalar and vector reads, stores with FORMAT above 77, atomics with a result, GCN shaders) still read base + index + soffset + immediate within NUM_RECORDS bytes when unswizzled with OOB_SELECT 2 or 3, and throw for swizzled or stride-style OOB_SELECT descriptors.
