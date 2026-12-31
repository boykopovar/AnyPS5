# shader

## add Functional

- [LDS atomic return order](../../../core/shader/recompiler/SpirvBackend/src/SpirvEmitter.cpp) (shader recompiler) - a wave64 compute program that reads the value of an LDS atomic keeps two lanes per invocation instead of spanning two host subgroups, because the subgroups apply their atomics in no fixed order. Targets with `laneOrderedLdsAtomics` still span it. Lane order then rests on the driver, as Vulkan does not guarantee it. On an RTX 4090 (621.14) `ds_add_rtn_u32`, `ds_inc_rtn_u32` and `ds_add_rtn_u64` return in lane order; other vendors are not measured. LDS atomics whose value is not read but whose result depends on the order (such as swap, compare and swap, mskor and float add), flat atomics on the LDS aperture and GDS atomics still run in spanned waves.
