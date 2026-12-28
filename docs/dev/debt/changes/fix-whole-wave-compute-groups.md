# shader

## add Functional

- [Workgroups that end inside a wave](../../../core/shader/recompiler/Translation/src/InstructionTranslator.cpp) (recompiler) - the lanes of the last wave past the workgroup's threads are missing in a compute program without an instruction that reads other lanes (`v_readlane_b32`, `v_permlane16_b32`, `v_permlanex16_b32`, DPP, `ds_swizzle_b32`, `ds_bpermute_b32`, `ds_permute_b32`) and in one run from a split plan (`APS5_SPLIT_TABLE_CALLS`): an EXEC written for the whole wave and compares under it lack their bits. With such an instruction the wave is completed and the added lanes start out of EXEC; the VGPRs they hold at the start on the console are unmeasured.
