# libSceAgc

## add Unknown function info

- [sceAgcQueueEndOfPipeActionPatchAddress](../../../core/libs/prx/libSceAgc/Patch/src/QueueEndOfPipeAction.cpp) (libSceAgc, NID `0fWWK5uG9rQ`) - the refusal is not measured on a console for this function. A packet that is neither RELEASE_MEM (0x49) nor EVENT_WRITE_EOP (0x47) returns 0x8a6c000c and is left unchanged, before the address is checked, as [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/87f59df17ae75b6303cfdf7a5d85b3d3ed664666/src/libs/agc.cpp#L3761-L3783) does. KytyPS5 also refuses EVENT_WRITE_EOP, which is patched here. A console returned the same code from `sceAgcWriteDataPatchSetAddressOrOffset` for a pointer that is not a packet ([Orbistoun](https://github.com/project-oops/Orbistoun/blob/0ddd668c60d10213f690136690f892f60d7b55aa/crates/orbistoun-hle/data/knowledge/libSceAgc.toml#L1275)). A packet of either type with another size still throws. Closes when: measured on a PS5.
