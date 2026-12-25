# libSceAgcDriver

## add Functional

- [HTILE Hi-Z patch after-state](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver) - a depth bind takes the HTILE words a recognized Hi-Z patch kernel leaves, as predicted when the patch was recorded, only while a write over the HTILE is still unfinished on the GPU; once the fence of every batch writing it has signaled, the bind reads the HTILE back. The patch predicts no words from a pending fill or mask clear once a batch writing the HTILE has finished, since the CPU may have stored over them since. A guest CPU store into the HTILE made after the guest saw a label written at the end of the patch's batch, but before that batch's fence signaled, is overwritten by the predicted words, as it is by the pending-fill and mask-clear paths of the same bind. Not measured on the console.
