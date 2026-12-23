# shader

## add Unknown function info

- [image_msaa_load](../../../core/shader/recompiler/Translation/src/MemoryInstructions/ImageInstructions.cpp) (shader) - DMASK selects fragments of the aligned group of four, as AMD's rocjitsu [measured](https://github.com/ROCm/rocm-systems/blob/349c8bef04a0246c7a90c77e455dab0f0ffea165/emulation/rocjitsu/lib/arith/COVERAGE.md) on RDNA2 (gfx1030); the PS5's gfx1013 is not measured. The same probes show parts that are not modelled: a two-fragment image repeats its fragments, an index past the last fragment selects the last group, the channel selectors of the T# are ignored, and colour formats with several channels return zero. Here such an index reaches the host image unchanged and the first component is read through the selectors. The unused half of an odd D16 result is written as zero where the probes keep it. TFE and LWE are rejected. Closes when: measured on a PS5
