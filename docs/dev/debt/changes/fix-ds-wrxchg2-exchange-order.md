# shader

## change [`ds_wrxchg2_rtn_b32`

- [`ds_wrxchg2_rtn_b32`, `ds_wrxchg2st64_rtn_b32`, `ds_wrxchg2_rtn_b64` and `ds_wrxchg2st64_rtn_b64`](../../../core/shader/recompiler/Translation/src/MemoryInstructions/SharedMemoryInstructions.cpp) are translated as two atomic swaps per invocation. Within a wave, single-wave, spanned-wave, and subgroup-control-barrier hosts separate phase 1 from phase 2 with `OpControlBarrier`; subgroup-scope hosts with `waveLdsMemoryBarriers` or subgroups wider than a wave serialize phase 1 then phase 2 through an elected lane via subgroup ballot and shuffle without control barriers. Multi-wave compute workgroups on hosts with subgroups narrower than a wave that do not span waves still emit no phase barrier, and RDNA2 `gfx1035` ordering across distinct waves is not guaranteed by hardware without `s_barrier`. `offset0 == offset1` matches single-lane measurements.
