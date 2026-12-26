# shader

## add Functional

- [Runtime graphics fields](../../../core/shader/recompiler/PipelineSpecialization.hpp) are opt-in. Graphics stages still specialize the image mode, written buffer misalignment and size tail. Sampled selectors also stay specialized when their state exceeds the available push constant space. Mixed-mode replay batches use the environment and warn about the captured mode.

# libSceAgcDriver

## add Functional

- [Runtime graphics descriptor limits](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) use the assembled draw stages to decide whether to specialize their image selectors. The check includes the final pipeline descriptor sets. It still needs to run when an expanded indirect record rebuilds its stages.
