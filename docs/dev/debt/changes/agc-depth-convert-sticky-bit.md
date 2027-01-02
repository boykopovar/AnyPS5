# libSceAgcDriver

## add Functional

- [D16 depth conversion on lavapipe](../../../core/libs/prx/libSceAgcDriver/Graphics/shaders/DepthConvert.comp) (libSceAgcDriver) - `roundedShift` takes the sticky bit of a 32-bit shift as `(low << 1u) != 0u`. The equivalent `(low & 0x7fffffffu) != 0u` breaks `agc_driver_d16_depth_copy` on lavapipe: LLVM 19 and later turn it into a float compare against zero, and llvmpipe runs compute shaders with denormals-are-zero from Mesa 26.1 (fragment shaders always), so a word whose bits look like a denormal reads as zero. D16 code 129 then converts to D24 0x008100 instead of 0x008101. Closes when: the lavapipe of every CI job sets a `denormal-fp-math` attribute on its JIT functions.
