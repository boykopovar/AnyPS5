# libSceAgcDriver

## add Functional

- [Guest stores newer than an image's GPU write](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - on Windows, where no pending snapshot is held, a CPU store made after the image's last GPU write while an import keeps its page out of the write watch is overwritten by the image's write-back: the page's return to the watch is not taken as a store. A CPU store seen by the watch before the page left it is lost the same way. Not measured in a title.
