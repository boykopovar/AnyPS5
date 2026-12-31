# libSceAmpr

## change [AMPR NOP guest payload faults]

- [AMPR NOP guest payload faults](../../../core/libs/prx/libSceAmpr/Export.cpp) (libSceAmpr) - `sceAmprCommandBufferNop`, `sceAmprCommandBufferNopWithData` and `sceAmprCommandBufferConstructNop` copy inputs in with `GuestCopyIn_nid_no_patch`, check destination writability with `GuestWritable_nid_no_patch`, and write the NOP packet and updated command-buffer counters with `GuestCopyOut_nid_no_patch` while preserving `errno`, returning `SCE_KERNEL_ERROR_EFAULT` without modifying the buffer on an unreadable input or an unusable command buffer `base`. Console error behaviour for those pointers has not been measured. Null data remains optional, and null payload still throws when the byte count is nonzero.
