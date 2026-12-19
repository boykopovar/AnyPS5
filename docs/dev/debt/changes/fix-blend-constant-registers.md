# libSceAgcDriver

## add Functional

- [Blend constant registers](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - a PS5 title's CB_BLEND registers are taken as red 0x105, blue 0x106, green 0x107 and alpha 0x108; AMD's public headers and PS4 titles have green at 0x106 and blue at 0x107. Read from disassembly, not measured on a console: PPSA24096 (0x648C68A) and PPSA21564 (0x4B9200) copy the register defaults of the group 0x105 to 0x108 (type 0x43FBD769) and store the second float of their blend color in the third register and the third float in the second. PPSA28183 (0x80CCD33) stores its four floats in register order instead, for a reason that is not known.
