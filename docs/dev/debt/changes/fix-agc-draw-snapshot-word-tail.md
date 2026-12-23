# libSceAgcDriver

## add Functional

- [Draw snapshot tails](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - `PrepareDrawBindings` copies a read-only input whose size is not a multiple of four up to the end of its last DWORD, because shaders load whole DWORDs. When the guest memory past the declared size is not readable, the rest of that DWORD is zero instead. Guest writes are tracked for the declared size only. A kept snapshot above the upload limit with such a size is copied again after a guest write instead of refreshed in place: the refresh only takes buffers of exactly the declared size.
