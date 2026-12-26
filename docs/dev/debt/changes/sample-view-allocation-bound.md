# libSceAgcDriver

## add Functional

- [Sampled array views past their registered memory](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureTiling.cpp) (libSceAgcDriver) - a sampled 1D-array, 2D-array or cube view that runs past the contiguous registered guest memory holding its base is clamped to the backed slices (whole cubes for a cube view) when one viewed slice or at most an eighth of them is unbacked, and throws otherwise. A shader that reads a clamped-off layer gets the last kept one; what the console samples there is not known. The eighth is a chosen bound, not a measured one. A view with no registered base, FMASK/CMASK, thick or level-major layouts and storage views are not bounded here. Not measured on hardware.
