# libSceAgcDriver

## add Functional

- [Graphics input retranslation](../../../core/libs/prx/libSceAgcDriver/Execution/src/VulkanDevice.cpp) (libSceAgcDriver) - A recorded graphics recipe holds the colour write masks after the draw cleared the masks of the outputs its pixel shader does not write, so a zero mask on an output is either the guest's own mask or one the draw cleared. When the retranslated fragment stage writes an output whose recorded mask is zero and no partial-write merge covers it, retranslation refuses the pipeline and the title builds it at its first draw. Closes when: the recipe records the guest's write masks before the draw clears them.
