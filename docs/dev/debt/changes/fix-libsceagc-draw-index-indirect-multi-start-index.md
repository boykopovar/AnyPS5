# libSceAgc

## add Functional

- [sceAgcDcbDrawIndexIndirectMulti](../../../core/libs/prx/libSceAgc/DcbDraw/src/DrawIndexed.cpp) (libSceAgc) - of the start-index register that modifier bit 1 names, only the register field 0 is measured: a PS5 (firmware 11.60, payload process; a title process may differ) wrote 0x008c0280 and 0x10000280 for modifier 2, and 0x008c008c and 0x10000280 for modifier 3, in two runs. That the field sits in bits 14 to 18 of the modifier is taken from sceAgcDcbDrawIndexIndirect. The packets were built, not submitted: that the CP writes each record's firstIndex to that register, and the order when the vertex offset names the same register (modifier 3; here the firstIndex is written last), are not measured. In a PS4 title's packets the driver still refuses these bits. Whether a title sets bit 1 is unchecked.
