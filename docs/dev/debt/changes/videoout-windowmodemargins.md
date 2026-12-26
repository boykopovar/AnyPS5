# libSceVideoOut

## change [sceVideoOutSetWindowModeMargins]

- [sceVideoOutSetWindowModeMargins](../../../core/libs/prx/libSceVideoOut/src/Output.cpp) (libSceVideoOut) - checks the handle and the margins and returns 0 without applying `top` or `bottom`, so the output pane always covers the full size (see `sceVideoOutGetResolutionStatus` below). Borderlands 4 (PPSA01494), Metal Gear Solid 4 (PPSA18194), MXGP 26 (PPSA30839) and Super Meat Boy 3D (PPSA31162) call it once each with margins computed at run time, so the margins they ask for are not known. A PS5 (firmware 11.60, payload process) returned 0 for the sampled margins from 0 up to 4095, including the pairs (100, 100), (2000, 2000) and (2160, 2160), and an error for -1 and for 4096 and up (the values are in the pull request); here every margin below 0 or from 4096 up is refused. Unmeasured: whether any larger sum is refused, the values between the samples, a single negative margin, a value below -1, and the effect on the pane
