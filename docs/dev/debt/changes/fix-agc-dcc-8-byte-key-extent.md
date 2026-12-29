# libSceAgcDriver

## change [DCC key stores]

- [DCC key stores](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DccMetadata.cpp) cover the console's DCC extent only for pipe-aligned DCC of single-level, single-layer 4-byte and 8-byte SW_64KB_R_X surfaces; other surfaces, and every texture and color target key read, cover one byte per 256 bytes. While that extent is longer than one key per 256 bytes, retention, writability and the uncompressed store cover the whole rounded extent (`DccKeyCount`), but `StorageTexture::keysReplacedByClear` proves a clear code the CPU wrote only over the first `DccKeyBytes` (one key per 256 bytes): a different clear code written there after the driver last checked is kept, while a clear rewrite confined to the keys past `DccKeyBytes` is not proved and the next write stores uncompressed keys over the rounded extent.

## change [DCC key fills over other images]

- [DCC key fills over other images](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - a uniform fill at a live image's `dccAddress`, at least one key per 256 bytes long, is a key fill of that image even when other live images overlap it, but only while it is no longer than the image's key extent (`DccKeyCount`, the pipe-aligned count); a longer one is classified by its overlaps as before. PPSA23126 fills the keys of a 2560x1440 8-byte target with exactly that extent (0x1e000 bytes). For 1, 2 and 16-byte surfaces the extent is one key per 256 bytes, so a fill of their whole metadata blocks over another live image is not recognized (`APS5_TRACE_DCC_KEYS` prints the length of the fills classified as keys, not of the refused ones).
