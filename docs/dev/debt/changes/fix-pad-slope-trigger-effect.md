# libScePad

## change only the commands the trigger mask selects are checked
- [scePadSetTriggerEffect](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - only the commands the trigger mask selects are checked: a selected command with a mode above 6 or a parameter out of range returns `INVALID_ARG` and changes neither trigger, an unselected one is ignored whatever it holds, and a mask of 0 or with a bit above 0x2 returns `INVALID_ARG`. Quake (PPSA01880) and Quake II (PPSA09477) pass mask 0x2 with the left command uninitialised. The ranges are read from the disassembly of the 13.60 module and Sony's Windows libScePad 1.9, not measured on a console. The 13.60 module also rejects modes above 3 for PS5 titles with an SDK below 4.00, which is not done here

## add Functional

- [scePadSetTriggerEffect, slope feedback](../../../core/libs/prx/libScePad/src/PadState.cpp) (libScePad) - the DualSense effect 0x22, its start and end zones and its two packed strengths are read from the disassembly of the 13.60 module, not measured on a console. What the kernel does with the block after the module's ioctl is unknown
- [scePadGetTriggerEffectState, feedback states](../../../core/libs/prx/libScePad/src/PadState.cpp) (libScePad) - slope feedback (effect nibble 4 of the input report) uses the feedback states 1 and 2, and both effects answer 1 while the trigger value is 0, even when the status nibble is 1 ([DualSenseStatus](../../../core/libs/prx/libSceVideoOut/include/DualSenseStatus.hpp)). Read from the disassembly of Sony's Windows libScePad 1.9; the PS5 kernel's own mapping was not read
