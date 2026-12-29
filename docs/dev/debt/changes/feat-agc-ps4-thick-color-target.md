# libSceAgcDriver

## add Functional

- [PS4 thick color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver, PS4) - not measured on a console. `CB_COLOR_ATTRIB` tile mode index 19 (1D thick) is drawn as a 3D target through the resident image of its volume. The CB registers carry no volume depth, so the volume is taken as `CB_COLOR_VIEW` slice max + 1 slices; a view shorter than the volume gets a resident image of the view's depth, kept coherent with a deeper 3D texture of the same memory only through guest memory. With `PA_CL_VS_OUT_CNTL` USE_VTX_RENDER_TARGET_INDX the vertex render target index selects the depth slice; without it the draw lands in slice 0. These throw: views starting past slice 0, multisampled targets, CMASK fast clears and FMASK compression, and the other thick and PRT tile modes.
