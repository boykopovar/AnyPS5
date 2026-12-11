# libSceAgcDriver

## add Functional

- [Pixel-interlock merges into DCC color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestTextureResource.cpp) (libSceAgcDriver) - not measured on a console. A merge into a multisampled DCC target or into a 2D array DCC target throws. A merge into one mip of a mipmapped DCC target keeps the gaps of mipmapped DCC color targets; an execution test draws into mip 1 of a pipe-aligned chain only. As for targets without DCC, a merge throws when its target has no resident image (`APS5_NO_RESIDENT_TARGETS`, a proxied target or an unrecorded draw). A one-sample merge binds a descriptor that carries the keys' address, alpha position and pipe alignment, so the descriptor names the same keys as the resident image the merge stores into.
