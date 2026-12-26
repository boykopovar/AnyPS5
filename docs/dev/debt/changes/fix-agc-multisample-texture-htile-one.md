# libSceAgcDriver

## add Functional

- [Multisampled texture no draw rendered to, over cleared HTILE](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MultisampleTarget.cpp) (libSceAgcDriver) - a Z64KBX one reads 1.0 where every HTILE word has ZMASK 0 and bit 31 set, and 0.0 where every word has ZMASK 0 and bit 31 clear, whatever the other bits hold. Measured on an RDNA 2 iGPU (gfx1036) at 1, 2, 4 and 8 samples, not on the console (gfx1013). That GPU also returns the clear value in the channels the format lacks, where the host returns 0, 0 and 1. HTILE that mixes clears to 0.0 and 1.0, or cleared and expanded tiles, throws, and so do compressed tiles (ZMASK 1 to 14; the same GPU reads 13 and 14 as stored). An 8-bit element, which that GPU reads by the stencil bits of the word, is taken as cleared only where every word is 0.
