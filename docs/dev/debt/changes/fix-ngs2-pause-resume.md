# libSceNgs2.native

## change [NGS2 port gain ramp]

- [NGS2 port gain ramp](../../../core/libs/prx/libSceNgs2.native/src/Render.cpp) (libSceNgs2.native) - PS4 uses the PS5 ramp. The PS4 11.00 module on PC rounds 0.3 to 0.7 differently (last value 0.174609512 vs 0.174609289) and stays flat after VoiceControl unpatches and reconnects a port, where PS5 ramps. With two sources the host adds voice 0 first. PS5 adds voice 1 first and fuses voice 0 into it. More sources, two ports or racks were not measured. On a playing PS5 standard sampler, PAUSE and RESUME before a render preserve the gain ramp without a fade-in. The PS4 standard sampler keeps its 64-frame fade-in here. Other rack types are unchanged. STOP_IMM has no 64-frame envelope here. Changes in matrix level count or patch width restart flat. Those layouts, PLAY while paused and callback and restart sequences are unmeasured. PS5 measurements used the 3.20 and 4.03 modules on PC
