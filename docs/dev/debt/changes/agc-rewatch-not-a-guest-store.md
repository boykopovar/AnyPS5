# libSceAgcDriver

## add Functional

- [Guest stores newer than an image's GPU write](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - on Windows, a CPU store made while an import keeps its page out of the write watch, after the image's last GPU write, is overwritten by the image's write-back when no pending snapshot is held: the page's return to the watch is not taken as a store. A CPU store seen by the watch before the page left it is lost the same way. If the block leaves the watch again before the write-back, the earlier return still counts as a store and the write-back leaves those pages to the guest. Not measured in a title.
