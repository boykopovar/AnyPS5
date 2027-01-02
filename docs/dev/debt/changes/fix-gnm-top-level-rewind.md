# libSceGnmDriver

## add Functional

- [REWIND in a submitted draw command buffer](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - a REWIND packet with its valid bit set in a draw command buffer given to `sceGnmSubmitCommandBuffers` or `sceGnmSubmitAndFlipCommandBuffers` returns 0, is skipped, and the packets after it run, as measured on a PS5 with firmware 13.60 in the payload process (#31894); only the return value was measured there. A clear-bit REWIND still throws. The Gnm path merges the streams into a copy and frees the copy once AGC has taken it, while AGC waits on a REWIND by reading its control word, and later the packets after it, at the address it was given; a set bit means the REWIND is already released, while a clear bit would wait in the copy for a release the title writes to its own buffer. A REWIND in a buffer the draw command buffer calls is read from the title's memory, so the copy does not affect it.
