# libSceNet

## add Functional

- [sceNetConnect and sceNetAccept ended by abort or close](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - on Windows a blocking `sceNetConnect` or `sceNetAccept` whose socket another thread aborts or closes returns `0x80410135` (`ECONNABORTED`), as `sceNetAccept` does after a shutdown. The console's code is not measured, and Linux returns the host's own error.
