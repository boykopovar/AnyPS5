# libSceAgcDriver

## add Functional

- [DCC keys that are readable but not writable](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DccMetadata.cpp) (libSceAgcDriver) - a fast clear over such keys throws before any texel is written: clear materialization, the single-sample color metadata pass, the resolve destination, resident and non-resident draw setup, and written storage images of draws (replayed ones included) and dispatches. The block, layer and CPU write-backs of a resident image and the draw target write-back still store texels before `MarkDccUncompressed`, which skips a key range of exactly one key per 256 surface bytes without a signal. A refused pipelined metadata pass fails in the worker through `Driver::ReportFailure`, not at enqueue. The storage-image, multi-attachment, multisample resolve and recipe replay checks have no test; the regression test covers 4-byte targets with 0000 and comp-to-single keys on Windows only.
