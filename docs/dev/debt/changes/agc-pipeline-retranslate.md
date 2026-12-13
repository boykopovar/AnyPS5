# libSceAgcDriver

## add Functional

- [Graphics pipeline retranslation](../../../core/libs/prx/libSceAgcDriver/tools/PipelineRetranslate.cpp) (libSceAgcDriver) - The warmer journals shaders that use the atomic lock table or shader sample counter for replay on the live device. Those shaders specialize with the live device's addresses. A declared fragment output into a bound colour target is uncovered when its recorded colour write mask is zero and no packed merge owns that output's writes (an unclamped normalized blend does not), because the input store omits the guest register mask and the live device records a zero mask for every output its own shader did not write. Closes when: the input store keeps the guest register masks and the warmer can reuse pipelines that specialize with live device addresses.

- [Shader sample counting with a split second color channel](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Pipeline.cpp) refuses the pipeline because two host draws would each increment the fragment shader's sample counter for the same guest draw. Closes when: only one of the channel passes contributes to the sample counter.
