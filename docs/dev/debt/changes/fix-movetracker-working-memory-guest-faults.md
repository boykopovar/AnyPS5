# libSceMoveTracker

## change [sceMoveTrackerGetWorkingMemorySize]

- [sceMoveTrackerGetWorkingMemorySize](../../../core/libs/prx/libSceMoveTracker/Export.cpp) (libSceMoveTracker) - what the two sizes cover is unknown beyond the parameter names. It follows firmware 13.42's libSceMoveTracker.sprx, read from its disassembly and run natively on x86-64 (not a console): a null pointer returns `0x80ef0003` and writes nothing; otherwise it stores the 32-bit values 0xa00000 and 0x800000 through the first and second pointer and returns 0. The first is module data 0x200000 plus the 0x800000 that an internal function returns; every rip-relative reference to that data in the module reads it. Since the module stores without checking, an unwritable non-null pointer calls `GuestFault_nid_no_patch`; when only the second is unwritable, the first has already been written.
