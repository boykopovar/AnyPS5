# libSceAcm

## add Functional

- [Unknown NID `9+f3tPdeyP0` ring guest access](../../../core/libs/prx/libSceAcm/Export.cpp) (libSceAcm) - the ring fields are read with `GuestCopyIn_nid_no_patch` and the two updated 32-bit fields are written together with `GuestCopyOut_nid_no_patch`, preserving host `errno`. A null argument returns null; an unreadable or unwritable non-null guest ring, including a range that wraps the address space, calls `GuestFault_nid_no_patch`. The firmware 13.42 disassembly checks only for null before directly accessing the ring and faults on a bad pointer; inaccessible-pointer behavior was not measured on console.
