# libSceAgcDriver

## add Functional

- [Bindless heap entries proven by their committed ranges](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (libSceAgcDriver) - a heap entry whose surface the write tracker does not cover as a whole keeps its slot across a present only when its committed ranges are unchanged and its texture is still current. The committed layout is one serial for the whole guest arena (commits, unwatches, allocation changes and forgotten pages anywhere), so any such change refreshes every entry proven this way; a per-range commit history would let unrelated commits keep them. How many entries this keeps in a title is not measured.
