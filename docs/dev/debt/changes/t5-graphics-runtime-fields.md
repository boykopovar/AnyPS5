# shader

## add Functional

- [Runtime graphics fields](../../../core/shader/recompiler/PipelineSpecialization.hpp) are opt-in. Graphics stages still specialize the image mode, written buffer misalignment and size tail. Sampled selectors also stay specialized when their state exceeds the available push constant space. Mixed-mode replay batches use the environment and warn about the captured mode.

# libSceAgcDriver

## add Functional

- [Runtime graphics descriptor limits](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) are checked for the final draw layout and rechecked when expanded indirect records rebuild their stages. An over-limit rebuild uses specialized selectors and then follows the ordinary draw path with its resulting layout.
