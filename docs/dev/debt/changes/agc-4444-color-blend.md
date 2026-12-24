# libSceAgcDriver

## change [Packed color target merges with another merged target]

- [Packed color target merges with another merged target](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - a blend or partial write of a 4_4_4_4 UNORM or 11_11_10 float target, throws when another color target of the draw also merges in the pixel shader (a second packed merge, staged or not, or an unclamped normalized blend), and so does any draw whose merged color targets share memory.

## add Functional

- [4_4_4_4 UNORM blending](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - single-sample targets use the ordered pixel-interlock merge, with clamped source values, independent color and alpha equations, and nearest-even export packing. Constant and dual-source factors, unclamped or multisampled blending, and blending together with a color logic operation still require separate implementations. Blending into a target with `CB_COLOR_INFO.ROUND_MODE` set throws: only plain exports were measured with it, and truncating makes the stored level depend on the blend's last bit. Closes when: the blend precision and rounding are measured with `ROUND_MODE` set. Console blend precision for this format is unmeasured.
