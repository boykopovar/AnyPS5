# libSceAjm.native

## remove [sceAjmBatchGetLog, sceAjmInstanceAvailable]

## remove [sceAjmInstanceExtend, sceAjmInstanceSwitch]

## add Unknown function info

- [sceAjmInstanceExtend, sceAjmInstanceSwitch, sceAjmInstanceAvailable and sceAjmBatchGetLog](../../../core/libs/prx/libSceAjm.native/src/DriverQueries.cpp) (libSceAjm.native) - follow firmware 13.42 ([reading](https://github.com/boykopovar/AnyPS5/issues/21856#issuecomment-6939955028), disassembly only, not run on a console): each checks its arguments, then returns the answer of one `ioctl` on the AJM device, which throws here as for `InstanceGetSize`. `Extend` and `Switch(context, codec, uint64_t flags, instance)` and `Available(context, codec, flags)`, with no fourth argument, return 0x8093000C for the flags `InstanceGetSize` refuses. `BatchGetLog(context, uint32_t size, void* buffer, void* out)` returns 0x80930005 for a size above 5000 or a null `buffer` or `out`

## add Functional

- [sceAjmDecWVorbisCreateSetupPacket](../../../core/libs/prx/libSceAjm.native/Export.cpp) (libSceAjmWVorbis, implemented in libSceAjm.native) - builds the two-part setup packet from readings of firmware 13.42 ([checks](https://github.com/boykopovar/AnyPS5/issues/21856#issuecomment-6939955028), [packet](https://github.com/boykopovar/AnyPS5/issues/21856#issuecomment-6958406673), [records](https://github.com/boykopovar/AnyPS5/issues/21856#issuecomment-6958575307); disassembly, not a console), with vgmstream's Wwise aoTuV 6.03 codebooks, which give the readings' counts and packet sizes. The readings leave open, and this chooses: sub-tables in breadth-first codeword order, unused table entries 0. Unlike the console, a builder error leaves `output` untouched, nothing is written past `outputCapacity`, an `inputSize` of 0 to 3 is checked like any other, at most 0x10000 input bytes are read, a first part over 0xFFFF bytes returns `0x8A6E0004`, and unreadable guest memory returns `0x8A6E0001`
