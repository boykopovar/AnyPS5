# libSceAgcDriver

## change [DCC key stores]

- [DCC key stores](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DccMetadata.cpp) cover the console's whole DCC extent for pipe-aligned SW_64KB_R_X surfaces of 1- to 16-byte elements, each array layer and mip chain included; other surfaces cover one byte per 256 bytes. The store also writes the keys inside that extent that no block uses. Metadata passes, a resident color target's clear proof and the copied (non-resident) path still read one byte per 256 bytes, so they judge a pipe-aligned color target by the first part of its keys. A uniform chain clears every mip tail level, while the console's texture unit gives keys to the first tail level only.

## change [DCC key fills over other images]

- [DCC key fills over other images](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - a uniform fill at a live image's `dccAddress` that covers every key a read of the image takes is a key fill of that image even when other live images overlap it, but only while it is no longer than the image's key extent (`DccKeyCount`); a longer one is classified by its overlaps as before. PPSA23126 fills the keys of a 2560x1440 8-byte target with exactly that extent (0x1e000 bytes). A shorter fill of a pipe-aligned image's keys clears some of its blocks only, so it is not a key fill, and the blocks read as cleared once the keys are scanned.
