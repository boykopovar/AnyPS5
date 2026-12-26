# libSceAudioOut

## change MAIN (type 0) format validation

- [sceAudioOut2PortCreate](../../../core/libs/prx/libSceAudioOut/src/AudioOut2Port.cpp) (libSceAudioOut) - only the MAIN type (0) is checked as measured; format and frequency checks of other types are unverified. A PS5 (firmware 11.60, payload process, system user) refused type 0x100 with formats 0x100, 0x800, 0x600 and 0x1100 in a context without object ports; with object ports or in a title it is unmeasured, so no refusal is modelled. PPSA03355 creates type 0x100 with format 0x100 and compares the result with 0x80268002. MAIN formats follow firmware 13.60: bits 8-11 accept 1, 2, 8 or 12, bits 0-6 accept 0 or 1, bit 7 requires 8 channels, bits 12-31 are ignored. MAIN frequencies follow the 11.60 run, which refused 44100, 96000, 0 and 1 Hz with 0x8026800a; the order of the two checks is unmeasured. Sample types are read as float and int16; bit 7's layout, the PCM effect of bits 12-31 and `flags` are unverified.
