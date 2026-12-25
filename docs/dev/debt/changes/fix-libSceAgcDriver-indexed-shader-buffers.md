# shader

## add Functional

- [Indexed shader buffer descriptors](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (libSceAgcDriver) - a shader buffer descriptor of type 3 addresses bytes as base + index + soffset + immediate, ignoring the stride field, and is bound for NUM_RECORDS bytes; out-of-bounds access follows the OOB_SELECT size modes, with reads past the bound range decided by the device robust buffer access. The GCN model semantics are not measured on hardware: swizzled indexed descriptors and stride-style OOB_SELECT modes throw, and whether a console read of an index past NUM_RECORDS returns zero or wraps is unknown. PPSA38500 story compute dispatches reach this path; a homebrew probe with a known index has not run.
