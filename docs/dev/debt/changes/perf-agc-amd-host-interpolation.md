# libSceAgcDriver

## add Functional

- [Host interpolation on RDNA3 and RDNA4](../../../core/libs/prx/libSceAgcDriver/Execution/include/FragmentBarycentric.hpp) (libSceAgcDriver) - on AMD's drivers and RADV, an attribute that a pixel shader only reads with `v_interp_p1_f32`/`v_interp_p2_f32` of one unchanged I/J pair is interpolated by the host, unless it shares its slot with one read per vertex or in another mode. From RDNA3 on the host's `v_interp_p10_f32` and `v_interp_p2_f32` are fused, while gfx1010 rounds the product before the sum (#29435), so the last bit of an attribute can differ from the console's. `APS5_NO_HOST_INTERPOLATION_FIRST=1` computes the attribute from the vertices instead, with two roundings per step, but subtracts the vertices in the shader; neither form is compared with console output.
