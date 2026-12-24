# libSceUserService

## change [sceUserServiceGetUserColor]

- [sceUserServiceGetUserColor](../../../core/libs/prx/libSceUserService/Export.cpp) (libSceUserService) - the profile colour corresponds to user index (0: blue, 1: red, 2: green, 3: pink); colours 1, 2 and 3 are assumed, not measured. In firmware 13.60 `libSceUserService.sprx` (`0x37e0`) the colour is written to the output unchecked once the user lookup succeeds, so an unwritable output faults and here calls `GuestFault_nid_no_patch` (read from disassembly, not measured).
