# libSceAgcDriver

## add Functional

- [PS4 depth planes in guest memory](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver, PS4) - a single-sample 32-bit PS4 plane reaches guest memory, in the GB_TILE_MODE its `DB_Z_INFO` names and with `DB_DEPTH_SIZE`'s pitch. It is tracked as one unit, so a flush stores and reloads the whole plane: 64 KiB units left texels past the first unit unstored on a Depth2D256 plane. D16, stencil and multisampled PS4 planes keep depth in the host image only. Binding the plane in another tile mode stores it in the old tiling, retires that surface and reloads the bytes in the new one. Not checked on a console. That `TILE_MODE_INDEX` names the tiling follows [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/443f022450f6857256e780daa3d5a14029a748f7/src/video_core/amdgpu/regs_depth.h#L281-L283) and GPCS4; `DB_DEPTH_INFO`'s array mode and macro-tile fields, which radeonsi programs on GFX7 instead, are not read.
