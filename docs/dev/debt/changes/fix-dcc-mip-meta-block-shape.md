# libSceAgcDriver

## add Unknown function info

- [DCC keys of a mipmapped color target](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DccMetadata.cpp) (libSceAgcDriver) - the viewed mip's key offset and count follow AMD addrlib's gfx10 `HwlComputeDccInfo` for pipe-aligned SW_64KB_R_X with one fragment: 4096-key meta blocks of 1 MiB of texels, 1024x1024 at 1 byte per element, 1024x512 at 2, 512x512 at 4, 512x256 at 8 and 256x256 at 16. Only the single-level 4-byte extent and an 8-byte chain (a 3200x1800 target, #26046) are measured on the console, and 4- and 16-byte chains (256x256 and 128x128) as its texture unit reads them; 1- and 2-byte chains are not.
