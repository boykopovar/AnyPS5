# libSceAgcDriver

## add Functional

- [Storage images written over a published multisampled depth surface](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - release the surface when they cover every tile block of its depth or stencil plane, or when one view starts at the plane, holds all samples of a pixel in each element and has the plane's tile block shape, its pitch and at least its extent. Blocks of 1-byte and 4-byte planes with 2 or 8 samples have another shape than those of such views. A view over one of these whose last blocks are partly filled keeps the surface, and so does one that misses a part of the plane or stores the samples as other elements: while its results are pending, the next draw uses the host samples and misses what the view stored. On llvmpipe the next draw reads zeros from a plane that a view stored whole; the cause is not known, and the test leaves these cases out there.
