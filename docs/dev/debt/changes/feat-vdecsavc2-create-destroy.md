# libSceVdecSavc2

## add Functional

- [sceSdecCreateSw2 and sceSdecDestroySw2 handle lifecycle](../../../core/libs/prx/libSceVdecSavc2/Export.cpp) - Updated to follow firmware 13.60 handle and workspace lifecycle (`sceSdecCreateSw2` validates `uint64_t` layout arithmetic, non-overlapping ranges between `blocks[1]`/`*handle` and block 0, and `GuestWritable` on the handle header, workspace header, codec object, `*handle`, and nonzero-sized `blocks[1]` (rejecting a null base) before writing, then initializes those block-0 structures, zeroes `blocks[1]`, and stores `*handle`, or zeroes any written block-0 handle header, workspace header, and codec object and returns `SdecInvalid` on failure without restoring `blocks[1]`; `sceSdecDestroySw2` returns 0 when null, unreadable, or already zero, pre-checks 16-byte writability at `+0x08..+0x17`, and clears `+0x08` and `+0x10`). Thread/mutex creation and codec virtual teardown remain unemulated.
