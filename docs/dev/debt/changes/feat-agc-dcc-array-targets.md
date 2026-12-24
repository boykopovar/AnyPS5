# libSceAgcDriver

## add Functional

- [DCC array color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Draw.cpp) (libSceAgcDriver) - a draw into slices of a single-level 2D array with DCC first stores each bound slice's uniform fast clear into guest memory from the CPU and marks its keys uncompressed, then renders through the array's resident image, which follows no keys. A slice with mixed keys keeps its stored texels, and a texture over the whole array reads the stored texels while only some slices hold clear keys.
