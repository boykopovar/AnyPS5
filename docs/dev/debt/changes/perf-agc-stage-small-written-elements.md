# libSceAgcDriver

## add Functional

- [Written staging minimum on discrete GPUs](../../../core/libs/prx/libSceAgcDriver/Graphics/include/MemoryPolicy.hpp) (libSceAgcDriver) - the lower bound of 1 KiB from which a written buffer element is staged device-local on a discrete GPU (`MemoryPolicy::writtenShadowMin`, 16 KiB on other devices) is not measured on AMD, Intel or Linux drivers, and no other value was measured. It comes from one title on one NVIDIA Windows system (CUSA02343: about 110 outputs of under 16 KiB per frame). A small element pays the same two copies and barriers as a large one, and a copy-in recorded while a render pass is open closes that pass; `APS5_WRITTEN_SHADOW_MIN_KIB` replaces the bound.
