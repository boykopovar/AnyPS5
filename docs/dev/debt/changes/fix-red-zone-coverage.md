# relinker

## change frames only leaf functions that start with pushes

- `--frame-red-zone` leaves the red zone of a leaf in place when its prologue or an exit cannot be made into a five-byte jump site, when a branch targets an instruction a site covers, when a branch inside the leaf targets the first instruction of a widened prologue, when another FDE branches into its body, or when a leaf without a frame pointer pushes or pops between its prologue and its exits ([framer](../../../core/relinker/codegen/src/x86/RedZoneFramer.cpp)). So do leaves with a frame pointer that allocate or that set it after their first instructions, exits that free another size, indirect jumps and other RSP arithmetic. A framed leaf starts with pushes, optionally a frame pointer or an allocation, or with neither, and leaves through exits that undo the allocation, pop the same registers and `ret` or jump out of its FDE. Short sites take in straight-line instructions, RIP-relative ones relocated, and conditional branches re-encoded with a 32-bit displacement.

## add Functional

- A red-zone leaf without pushes or an allocation whose exits `--frame-red-zone` cannot widen is framed through its entry: the stub lowers RSP and calls the rest of the leaf, whose `ret` returns to the stub, which raises RSP and returns ([framer](../../../core/relinker/codegen/src/x86/RedZoneFramer.cpp)). Every RSP operand moves by the shift plus eight, the stub's return address, and no exit is patched. Such a leaf that jumps out of its FDE keeps its red zone, since the code it jumps to would find the stub's return address where the caller's stack arguments were.
- `--frame-red-zone` frames a leaf with a frame pointer whose indirect jumps all read a jump table only when its pushes and each of its exits make five bytes on their own and its body neither pushes nor pops, since no case then starts inside a site ([framer](../../../core/relinker/codegen/src/x86/RedZoneFramer.cpp)).
