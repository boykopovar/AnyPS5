# relinker

## add Functional

- With `--frame-red-zone`, a leaf the in-place framing refuses is copied whole into a framed stub ([relocation](../../../core/relinker/codegen/src/x86/RedZoneFramer.cpp)). A `jmp` through a register counts as a jump table only when an indexed load or a 64-bit register add builds that register in the eight instructions before it, with no branch in between. A `jmp` through a memory operand counts as one only when that operand is indexed. Any indirect `jmp` counts as one when the leaf holds instructions, other than padding and `ud2`, that no direct branch reaches. A table reached any other way is taken as a tail exit: its cases then run in the original code with the red zone exposed, and one that branches back into the first bytes of the leaf lands inside the entry jump. Branches into a leaf from another executable segment are not seen. A stack store that starts below a pushed slot and reaches into it is lost to the later pop.
