# libSceAgc

## add Functional

- [Blend color register defaults](../../../core/libs/prx/libSceAgc/Command/include/RegisterDefaultsData.hpp) (libSceAgc) - the group 0x43FBD769 lists its registers as 0x105, 0x107, 0x106, 0x108 (red, blue, green, alpha). The order comes from disassembly and from SharpEmu's table, not from a console dump: PPSA24096 (0x648C68A) and PPSA21564 (0x4B9200) store the green float of their blend color in the third entry and the blue float in the second. PPSA28183 (0x80CCD33) stores its four floats in the order of the entries, for a reason that is not known.
