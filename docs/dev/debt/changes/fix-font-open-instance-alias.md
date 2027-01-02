# libSceFont

## add Unknown function info

- [sceFontOpenFontInstance](../../../core/libs/prx/libSceFont/src/Open.cpp) (libSceFont) - unmeasured whether a console rejects `setupFont == fontHandle`, retains the shared font object once per call, or keeps the existing reference, and unmeasured what it does to a distinct `setupFont` on failure, to a distinct already-open owned `setupFont` (assumed to be uninitialized caller storage, so overwriting it does not lock, unlink or release it), or to partially overlapping handle buffers (which still trigger overlapping `memcpy` UB and corrupt `source`). Here a self-aliased call keeps the handle's single reference and state without copying over itself and is not closed on a late `pFontHandle` copy-out failure, while a failed call before copy-out leaves any non-null `setupFont` untouched and a late `pFontHandle` copy-out failure closes a distinct `setupFont`.
