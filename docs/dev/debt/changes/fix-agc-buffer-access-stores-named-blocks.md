# libSceAgcDriver

## add Functional

- [Stores a GPU reader triggers](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver): the store of pending storage-image results that a GPU reader triggers is recorded in front of the reader, so guest stores made into the stored bytes before that batch runs are overwritten. A buffer a shader binds over part of a write-watched image tracked as one layer (linear, thick, or tiled off a 64 KiB base; without DCC metadata, not drawn) stores only the 64 KiB blocks the binding names and leaves the rest pending. It still covers every byte of those blocks; every other reader (a texture or image made over the memory, a buffer copy, indirect arguments) and every other image (tracked per array layer, with DCC metadata, drawn, or outside the write watch) stores each pending layer the access overlaps whole.
